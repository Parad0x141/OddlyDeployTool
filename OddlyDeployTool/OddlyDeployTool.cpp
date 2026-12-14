// OddlyDeployTool.cpp : the entry point of the tool, and the five
// zones it draws.
//
// The window is a plain Win32 window rather than a dialog template,
// because ImGui draws into its client area: the layout lives in
// DrawInterface below instead of in an .rc file. The message loop
// is the standard one, and a frame is three calls into the
// renderer.
//
// Every button reads and writes one WindowState, the same struct
// the tests build, so the rules about who wins between a pick and
// the discovery are written once and read back by both sides.

#include <windows.h>
#include <objbase.h>   // CoInitializeEx, the pickers are COM objects
#include <shobjidl.h>  // IFileOpenDialog, the folder and image pickers

#include <atomic>       // the flag the worker raises when it is done
#include <cmath>        // std::ceil, the window height is a float
#include <filesystem>
#include <string>
#include <thread>       // the copies run off the main thread
#include <unordered_set>
#include <vector>

#include "Deploy.hpp"
#include "GamePathDiscovery.hpp"
#include "Interface.hpp"
#include "Renderer.hpp"
#include "Style.hpp"
#include "Upload.hpp"

// CoInitializeEx, CoCreateInstance and CoTaskMemFree live in ole32.
// Declared here rather than in the project settings so it travels
// with the code that uses it
#pragma comment(lib, "ole32.lib")

// The state, the palette and every helper the window uses are
// declared in the headers above, in the namespace of the tool
using namespace OddlyDeployTool;

// ImGui keeps this one out of its header on purpose, so that the
// header does not drag <windows.h> into every file that includes
// it, and asks each application to copy the line instead. The
// return value is a claim, the same one the window procedure
// makes: non zero means the message was consumed
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(
	HWND window, UINT message, WPARAM wParam, LPARAM lParam);

namespace
{
	// The window procedure needs the renderer when the size changes
	// and has no other way to reach it. It is set once the renderer
	// is up, which also keeps ImGui out of the messages the window
	// receives while it is being created
	Renderer* g_renderer = nullptr;

	// The deploy runs on its own thread: six hundred megabytes take
	// long enough that a window which stops painting looks like it
	// has crashed. The worker writes its progress as it goes and
	// its answer when it is done; the frame reads the progress
	// every frame and the answer once, on the flag that says it is
	// there. The three live here rather than in the WindowState
	// because that struct is plain data a test builds without a
	// window, a thread or an atom in it
	DeployProgress g_progress;
	std::thread g_deployThread;
	std::atomic<bool> g_deployFinished{ true };


	// What the worker hands over. The message is written by the
	// worker with the very runtime, games and destination the run
	// was given, so a row changed while the copies were going can
	// never change what the line says
	struct DeployOutcome
	{
		// A refusal that becomes a question instead of a line
		bool askOverwrite = false;

		std::wstring status;
		bool statusIsError = false;

		// The folder the copies landed in, on a run that worked:
		// the upload tab sends it and never asks where it is
		std::filesystem::path www;
	};

	DeployOutcome g_outcome;

	// The upload runs on its own thread for the very reason the
	// deployment does: six hundred megabytes over a network take
	// long enough that a window which stops painting looks like it
	// has crashed. The three are the same three as above, and the
	// two jobs never run at the same time
	UploadProgress g_uploadProgress;
	std::thread g_uploadThread;
	std::atomic<bool> g_uploadFinished{ true };


	struct UploadOutcome
	{
		std::wstring status;
		bool statusIsError = false;
	};

	UploadOutcome g_uploadOutcome;

	LRESULT CALLBACK WindowProcedure(HWND window, UINT message,
		WPARAM wParam, LPARAM lParam)
	{
		if (g_renderer != nullptr &&
			ImGui_ImplWin32_WndProcHandler(window, message, wParam, lParam))
			return TRUE;

		switch (message)
		{
		case WM_SIZE:
			if (g_renderer != nullptr && wParam != SIZE_MINIMIZED)
				g_renderer->Resize(LOWORD(lParam), HIWORD(lParam));
			return 0;

		case WM_DESTROY:
			PostQuitMessage(0);
			return 0;
		}

		return DefWindowProcW(window, message, wParam, lParam);
	}


	// The one dialog behind both pickers: a folder for one, a file
	// for the other, and the filter that keeps the file picker from
	// offering everything else. Cancelled, or pointing at something
	// that is not a path on the disk, and it comes back empty, which
	// the callers read as "nothing chosen" and leave the state alone
	std::filesystem::path PickPath(HWND owner, const wchar_t* title,
		bool folderOnly, const wchar_t* filter)
	{
		IFileDialog* dialog = nullptr;

		if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr,
			CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))))
			return {};

		// GetOptions and SetOptions speak FILEOPENDIALOGOPTIONS and
		// not DWORD, so the flags live in one of those
		FILEOPENDIALOGOPTIONS options = FOS_FORCEFILESYSTEM;
		dialog->GetOptions(&options);

		options = static_cast<FILEOPENDIALOGOPTIONS>(options |
			FOS_PATHMUSTEXIST | FOS_FILEMUSTEXIST);

		if (folderOnly)
			options = static_cast<FILEOPENDIALOGOPTIONS>(options | FOS_PICKFOLDERS);

		dialog->SetOptions(options);
		dialog->SetTitle(title);

		if (filter != nullptr)
		{
			const COMDLG_FILTERSPEC types[] = { { L"Disc images", filter } };
			dialog->SetFileTypes(1, types);
			dialog->SetFileTypeIndex(1);
		}

		std::filesystem::path result;

		if (SUCCEEDED(dialog->Show(owner)))
		{
			IShellItem* item = nullptr;

			if (SUCCEEDED(dialog->GetResult(&item)))
			{
				PWSTR name = nullptr;

				// SIGDN_FILESYSPATH and not SIGDN_DESKTOPABSOLUTEPARSING,
				// because only the first one comes back as a path the
				// file functions of the standard library can open
				if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &name)))
				{
					result = name;
					CoTaskMemFree(name); // Windows allocated it
				}

				item->Release();
			}
		}

		dialog->Release();
		return result;
	}


	std::filesystem::path PickFolder(HWND owner, const wchar_t* title)
	{
		return PickPath(owner, title, true, nullptr);
	}


	std::filesystem::path PickImage(HWND owner, const wchar_t* title)
	{
		return PickPath(owner, title, false, L"*.iso");
	}


	// Where the executable sits, and therefore where the destination
	// points before the user has chosen anything: the one default
	// that cannot be wrong, because it exists on every machine and
	// is the folder the tool was started from
	std::filesystem::path ExecutableFolder()
	{
		std::wstring buffer(32768, L'\0');

		const DWORD length = GetModuleFileNameW(nullptr, buffer.data(),
			static_cast<DWORD>(buffer.size()));

		if (length == 0 || length >= buffer.size())
			return {};

		buffer.resize(length);
		return std::filesystem::path(buffer).parent_path();
	}


	// What the release line says when the folder did not pass: the
	// names while they are few enough to read, the count when they
	// are not. A folder holding nothing at all is the count, since
	// nine names in a row tell the user no more than "none of them"
	std::wstring ReleaseReport(const MissingFiles& missing)
	{
		if (missing.size() <= kInlineMissingLimit)
			return L"Missing: " + DescribeMissing(missing);

		return L"Missing " + std::to_wstring(missing.size()) + L" of the " +
			std::to_wstring(kReleaseFiles.size()) + L" release files";
	}


	// The release folder was picked, so it is scanned and validated
	// here and nowhere else. The folder itself is kept even when it
	// fails, because the user has to see which one was judged, and
	// the report says why it was not taken
	void SelectRelease(WindowState& state, const std::filesystem::path& folder)
	{
		state.releaseFolder = folder;

		const auto files = ScanFolder(folder);

		if (!files)
		{
			state.releaseReady = false;
			state.releaseReport = L"Cannot read the select folder !";
			return;
		}

		const auto valid = ValidateReleaseFiles(*files);

		state.releaseReady = valid.has_value();
		state.releaseReport = valid ? std::wstring{} : ReleaseReport(valid.error());
	}


	// One row of the games zone: a folder or an image the user
	// picked, run through the same builder the discovery uses. An
	// empty answer leaves the previous pick where it was, so a bad
	// choice never costs them a good one, and the reason comes back
	// in the report line instead of in a popup
	void SelectGame(GameRow& row, HWND owner, bool asImage)
	{
		const std::filesystem::path picked = asImage
			? PickImage(owner, L"Select an ISO image")
			: PickFolder(owner, L"Select a game folder");

		if (picked.empty())
			return;

		std::vector<GameSource> found;
		std::unordered_set<std::wstring> seen;
		std::wstring reason;

		if (asImage)
			ConfirmImage(picked, found, seen, &reason);
		else
			ConfirmCandidate(picked, found, seen, &reason);

		if (found.empty())
		{
			row.report = std::move(reason);
			row.reportIsError = true;
			return;
		}

		row.chosen = std::move(found.front());
		row.report = L"Using your pick.";
		row.reportIsError = false;
	}


	// The discovery runs once, before the first frame: default
	// paths only, and only what the validation confirmed. A row that
	// already holds a source keeps it, which at this point means the
	// first game of its kind found on the machine
	void DiscoverInto(WindowState& state)
	{
		for (const GameSource& found : DiscoverGames())
		{
			for (GameRow& row : state.games)
			{
				if (row.kind == found.kind &&
					row.discovered.kind == GameKind::Unknown)
				{
					row.discovered = found;
				}
			}
		}
	}


	std::wstring DescribeError(DeployError error)
	{
		switch (error)
		{
		case DeployError::NoGameFiles:      return L"No game was chosen.";
		case DeployError::DestinationTaken: return L"The www folder already contains files.";
		case DeployError::BadDestination:   return L"The destination could not be used.";
		case DeployError::NotEnoughSpace:   return L"There is not enough free space on this drive.";
		case DeployError::CopyFailed:       return L"A file could not be copied.";
		case DeployError::ManifestFailed:   return L"The manifest could not be written.";
		}

		return L"The deployment failed.";
	}


	// The same size in a unit a person reads: one decimal on the
	// biggest unit, whole numbers below it, so the line stays one
	// line and 340 MB never reads as 0 GB
	std::wstring BytesToText(std::uintmax_t bytes)
	{
		constexpr std::uintmax_t kKilo = 1024;
		constexpr std::uintmax_t kMega = kKilo * 1024;
		constexpr std::uintmax_t kGiga = kMega * 1024;

		if (bytes >= kGiga)
			return std::to_wstring(bytes / kGiga) + L"." +
				std::to_wstring((bytes % kGiga) * 10 / kGiga) + L" GB";

		if (bytes >= kMega)
			return std::to_wstring(bytes / kMega) + L" MB";

		if (bytes >= kKilo)
			return std::to_wstring(bytes / kKilo) + L" KB";

		return std::to_wstring(bytes) + L" B";
	}


	// The line a drive too small gets: both numbers, because the
	// only thing the user can do with the message is free some room
	// and they need to know how much
	std::wstring DescribeNoRoom(const std::filesystem::path& destination,
		const RuntimeSource& runtime, const std::vector<GameSource>& games)
	{
		std::error_code err;
		const std::filesystem::space_info space =
			std::filesystem::space(destination, err);

		return L"This deployment needs " +
			BytesToText(DeploymentSize(runtime, games)) +
			L", this drive has " + BytesToText(err ? 0 : space.available) +
			L" free.";
	}


	// The deploy button, and the only place that writes to disk.
	// Refuse runs first so an occupied destination stops before a
	// single file is written, and the refusal is the one outcome
	// that becomes a question instead of a message.
	//
	// The copies run on a thread of their own: six hundred
	// megabytes take long enough that a window which stops
	// painting looks like it has crashed, and the bar can only
	// move if the frame keeps running
	void RunDeploy(WindowState& state, DeployPolicy policy)
	{
		// A second click while the first run is still going would
		// put a second writer on the same folder
		if (state.deploying)
			return;

		// Everything the worker needs is copied out of the state
		// here: a row the user clears while the copies are going
		// changes nothing about a run that has already started
		const RuntimeSource runtime{ state.releaseFolder };
		std::vector<GameSource> games = ChosenGames(state.games);
		const std::filesystem::path destination = state.destination;

		state.deploying = true;
		g_deployFinished.store(false, std::memory_order_relaxed);

		g_deployThread = std::thread(
			[runtime, games = std::move(games), destination, policy]()
			{
				DeployOutcome outcome;

				const auto report =
					Deploy(runtime, games, destination, policy, &g_progress);

				if (report)
				{
					outcome.www = destination / kUploadFolder;
					outcome.status = L"Deployed " +
						std::to_wstring(report->filesCopied) +
						L" files to " + outcome.www.wstring();
				}
				else if (report.error() == DeployError::DestinationTaken)
				{
					outcome.askOverwrite = true;
				}
				else if (report.error() == DeployError::NotEnoughSpace)
				{
					outcome.status = DescribeNoRoom(destination, runtime, games);
					outcome.statusIsError = true;
				}
				else
				{
					outcome.status = DescribeError(report.error());
					outcome.statusIsError = true;
				}

				g_outcome = std::move(outcome);

				// Last, and with a release: everything the frame is
				// about to read is in place before it is told so
				g_deployFinished.store(true, std::memory_order_release);
			});
	}


	// What an upload says when it did not work, in the same voice
	// as DescribeError
	std::wstring DescribeUploadError(UploadError error)
	{
		switch (error)
		{
		case UploadError::BadSource:       return L"The folder to send cannot be read.";
		case UploadError::NoConnection:    return L"The server did not answer.";
		case UploadError::BadLogin:        return L"The server refused the identity.";
		case UploadError::BadRemoteFolder: return L"The folder on the server could not be made.";
		case UploadError::TransferFailed:  return L"A file could not be sent.";
		}

		return L"The upload failed.";
	}


	// What the upload says when the server did not keep everything.
	// The names while they are few enough to read, the count when
	// they are not, exactly like the release line above
	std::wstring DescribeLost(const std::vector<std::wstring>& lost,
		std::size_t sent)
	{
		if (lost.size() <= kInlineMissingLimit)
		{
			std::wstring names;

			for (const std::wstring& name : lost)
			{
				if (!names.empty())
					names += L", ";

				names += name;
			}

			return L"Sent " + std::to_wstring(sent) +
				L" files, the server is missing: " + names;
		}

		return L"Sent " + std::to_wstring(sent) +
			L" files, the server is missing " +
			std::to_wstring(lost.size()) + L" of them.";
	}


	// One field of the server form, bound to the wide string the
	// state keeps: ImGui only speaks UTF8, so the value crosses
	// once on its way in and once again on its way out
	bool InputWide(const char* label, std::wstring& value,
		ImGuiInputTextFlags flags = 0)
	{
		std::string buffer = ToUtf8(value);
		buffer.resize(buffer.size() + 256, '\0'); // room to type in

		if (!ImGui::InputText(label, buffer.data(), buffer.size(), flags))
			return false;

		value = ToWide(std::string_view(buffer.c_str()));
		return true;
	}


	// The upload button, and the second place that talks to the
	// world. The folder is the one the deployment left behind, so
	// nobody has to say twice where the result sits
	void RunUpload(WindowState& state)
	{
		if (state.uploading || state.uploadWww.empty())
			return;

		// Everything the worker needs is copied out of the state
		// here, for the same reason the deployment does it
		const UploadSettings settings = state.server;
		const std::filesystem::path www = state.uploadWww;

		state.uploading = true;
		g_uploadFinished.store(false, std::memory_order_relaxed);

		g_uploadThread = std::thread([settings, www]()
			{
				UploadOutcome outcome;

				const auto report = Upload(www, settings, &g_uploadProgress);

				if (report)
				{
					// A send that went through is only half the
					// answer: the server has to still have the
					// files when it is over
					if (report->missing.empty())
					{
						outcome.status = L"Uploaded " +
							std::to_wstring(report->filesUploaded) +
							L" files to " + settings.host;
					}
					else
					{
						outcome.status = DescribeLost(report->missing,
							report->filesUploaded);
						outcome.statusIsError = true;
					}
				}
				else
				{
					outcome.status = DescribeUploadError(report.error());
					outcome.statusIsError = true;
				}

				g_uploadOutcome = std::move(outcome);

				// Last, and with a release, like the deployment
				g_uploadFinished.store(true, std::memory_order_release);
			});
	}


	// The first zone: the folder the nine release files come from
	void DrawRelease(WindowState& state, HWND owner)
	{
		ImGui::SeparatorText("RELEASE FOLDER");

		// An empty answer is the dialog being closed, and that is
		// not a folder being judged: the pick already made stays
		// where it is, the report keeps what it said, and nothing
		// new is put on the line. The game rows have always worked
		// this way, and the release row has to as well
		if (ImGui::Button("Select runtime folder"))
		{
			const std::filesystem::path picked =
				PickFolder(owner, L"Select the runtime folder");

			if (!picked.empty())
				SelectRelease(state, picked);
		}

		ImGui::SameLine();

		if (state.releaseFolder.empty())
			ImGui::TextColored(Palette::Muted, "no folder chosen yet");
		else
			ImGui::TextUnformatted(ToUtf8(state.releaseFolder.wstring()).c_str());

		if (!state.releaseReport.empty())
			ImGui::TextColored(Palette::Red, "%s",
				ToUtf8(state.releaseReport).c_str());
	}


	// The state of a game row, as a chip and not as a plain word:
	// green with dark letters when the files are there, dark with
	// muted letters when they are not. It is drawn rather than
	// styled, because a button would answer the mouse and this
	// answers nothing
	void DrawStateChip(bool found)
	{
		const char* text = found ? "found" : "not found";

		const ImVec2 at = ImGui::GetCursorScreenPos();
		const ImVec2 size = ImGui::CalcTextSize(text);
		const ImVec2 padding(10.0f, 2.0f);

		const ImVec2 end(at.x + size.x + padding.x * 2.0f,
			at.y + size.y + padding.y * 2.0f);

		ImDrawList* draw = ImGui::GetWindowDrawList();

		draw->AddRectFilled(at, end,
			ImGui::GetColorU32(found ? Palette::Green : Palette::Glass), 5.0f);

		draw->AddText(ImVec2(at.x + padding.x, at.y + padding.y),
			ImGui::GetColorU32(found ? Palette::Background0 : Palette::Muted), text);

		ImGui::Dummy(ImVec2(end.x - at.x, end.y - at.y));
	}


	// The second zone: one row per game, the discovery first and the
	// pick over it. The buttons never clear a pick on their own, a
	// pick is only replaced by another pick or by the clear button
	void DrawGame(GameRow& row, HWND owner)
	{
		ImGui::PushID(static_cast<int>(row.kind));

		const GameSource* source = Effective(row);

		// The name of the game and the state of its files, at a
		// bigger size than the rows below them: this is the line
		// the eye lands on, and it was reading like any other one
		ImGui::SetWindowFontScale(1.2f);
		ImGui::TextUnformatted(ToUtf8(GameLabel(row.kind)).c_str());
		ImGui::SameLine();
		DrawStateChip(source != nullptr);
		ImGui::SetWindowFontScale(1.0f);

		if (source != nullptr)
		{
			const bool isPicked = (row.chosen.kind != GameKind::Unknown);

			ImGui::TextColored(Palette::Muted, "%s%s",
				ToUtf8(source->origin.wstring()).c_str(),
				isPicked ? "   (your pick)" : "");
		}

		if (ImGui::Button("Select folder"))
			SelectGame(row, owner, false);

		ImGui::SameLine();

		if (ImGui::Button("Select ISO file"))
			SelectGame(row, owner, true);

		if (row.chosen.kind != GameKind::Unknown)
		{
			ImGui::SameLine();

			if (ImGui::Button("Clear"))
			{
				row.chosen = GameSource{};
				row.report.clear();
				row.reportIsError = false;
			}
		}

		if (!row.report.empty())
			ImGui::TextColored(row.reportIsError ? Palette::Red : Palette::Green,
				"%s", ToUtf8(row.report).c_str());

		ImGui::PopID();
	}


	// The third zone: the folder the user hands over. Everything the
	// deployment writes goes into a www folder the tool makes inside
	// it, so what they chose can hold anything else of theirs and is
	// never judged and never written to
	void DrawDestination(WindowState& state, HWND owner)
	{
		ImGui::SeparatorText("DESTINATION");

		if (ImGui::Button("Select destination"))
		{
			const std::filesystem::path picked =
				PickFolder(owner, L"Select the destination folder");

			if (!picked.empty())
				state.destination = picked;
		}

		ImGui::SameLine();

		if (state.destination.empty())
		{
			ImGui::TextColored(Palette::Muted, "no folder chosen yet");
			return;
		}

		ImGui::TextUnformatted(ToUtf8(state.destination.wstring()).c_str());
		ImGui::TextColored(Palette::Muted, "files will be copied to -> %s",
			ToUtf8((state.destination / kUploadFolder).wstring()).c_str());
	}


	// The fourth zone: the one button that writes, disabled until
	// there is something to write, somewhere to write it to, and
	// no run of its own still going
	void DrawDeploy(WindowState& state)
	{
		const bool ready = state.releaseReady &&
			!state.destination.empty() &&
			!ChosenGames(state.games).empty();

		ImGui::PushStyleColor(ImGuiCol_Button, Palette::Primary);
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Palette::PrimaryHovered);
		ImGui::PushStyleColor(ImGuiCol_ButtonActive, Palette::PrimaryActive);

		ImGui::BeginDisabled(!ready || state.deploying);

		if (ImGui::Button("Deploy", ImVec2(ImGui::GetContentRegionAvail().x, 0.0f)))
			RunDeploy(state, DeployPolicy::Refuse);

		ImGui::EndDisabled();
		ImGui::PopStyleColor(3);
	}


	// The fifth zone: the question the fourth one can raise, the
	// bar while the copies run, and the line they end with. An
	// occupied destination is asked about before anything is
	// written, and the only two answers offered are the ones that
	// were decided on. Cancel closes it, Overwrite runs the deploy
	// again with the permission to replace the folder once the
	// copy is done
	void DrawStatus(WindowState& state)
	{
		// A run that finished hands its answer over exactly once,
		// and the frame that sees the flag go up is the one that
		// puts it on screen. The worker is joined here, never
		// anywhere else: a thread that is finished is still a
		// thread until somebody has taken it back
		if (state.deploying && g_deployFinished.load(std::memory_order_acquire))
		{
			g_deployThread.join();
			state.deploying = false;

			if (g_outcome.askOverwrite)
			{
				state.confirmOverwrite = true;
			}
			else
			{
				state.status = std::move(g_outcome.status);
				state.statusIsError = g_outcome.statusIsError;

				// A deployment that worked left a folder ready to
				// travel, so the upload tab already knows where it
				// is and never asks for it a second time
				if (!g_outcome.www.empty())
					state.uploadWww = std::move(g_outcome.www);
			}
		}

		if (state.confirmOverwrite)
		{
			ImGui::OpenPopup("The www folder is not empty");
			state.confirmOverwrite = false;
		}

		ImGui::SetNextWindowSize(ImVec2(480.0f, 0.0f), ImGuiCond_Appearing);

		if (ImGui::BeginPopupModal("The www folder is not empty", nullptr,
			ImGuiWindowFlags_AlwaysAutoResize))
		{
			ImGui::TextUnformatted(
				"The www folder already contains files.\n"
				"Overwriting replaces it only once everything is copied.");

			ImGui::Separator();

			if (ImGui::Button("Cancel", ImVec2(140.0f, 0.0f)))
				ImGui::CloseCurrentPopup();

			ImGui::SetItemDefaultFocus();

			ImGui::SameLine();

			if (ImGui::Button("Overwrite", ImVec2(140.0f, 0.0f)))
			{
				RunDeploy(state, DeployPolicy::Overwrite);
				ImGui::CloseCurrentPopup();
			}

			ImGui::EndPopup();
		}

		// The bar while the copies run, the line when they are
		// over: the two never show together, because the line is
		// an answer and there is none while there is still work
		if (state.deploying)
		{
			const std::uintmax_t done =
				g_progress.bytesDone.load(std::memory_order_relaxed);
			const std::uintmax_t total =
				g_progress.bytesTotal.load(std::memory_order_relaxed);

			const double fraction = (total > 0)
				? static_cast<double>(done) / static_cast<double>(total)
				: 0.0;

			ImGui::ProgressBar(static_cast<float>(fraction),
				ImVec2(ImGui::GetContentRegionAvail().x, 0.0f));
		}
		else if (!state.status.empty())
		{
			ImGui::TextColored(state.statusIsError ? Palette::Red : Palette::Green,
				"%s", ToUtf8(state.status).c_str());
		}
	}


	// The upload, in a tab of its own: the identity of the server,
	// the folder the deployment left behind, and the same bar the
	// deployment uses. It is kept out of the deployment zones so
	// that neither one ever crowds the other
	void DrawUpload(WindowState& state, HWND owner)
	{
		// A run that finished hands its answer over exactly once,
		// and the frame that sees the flag go up is the one that
		// puts it on screen
		if (state.uploading && g_uploadFinished.load(std::memory_order_acquire))
		{
			g_uploadThread.join();
			state.uploading = false;
			state.uploadStatus = std::move(g_uploadOutcome.status);
			state.uploadStatusIsError = g_uploadOutcome.statusIsError;
		}

		ImGui::SeparatorText("SERVER");

		static const char* protocols[] = { "FTP", "FTPS", "SFTP" };
		int protocol = static_cast<int>(state.server.protocol);

		if (ImGui::Combo("Protocol", &protocol, protocols, 3))
		{
			state.server.protocol = static_cast<UploadProtocol>(protocol);

			// The port comes with the protocol, so it follows
			state.server.port = DefaultPort(state.server.protocol);
		}

		InputWide("Host", state.server.host);

		int port = state.server.port;

		if (ImGui::InputInt("Port", &port) && port >= 0 && port <= 65535)
			state.server.port = static_cast<std::uint16_t>(port);

		InputWide("User", state.server.user);
		InputWide("Password", state.server.password, ImGuiInputTextFlags_Password);
		InputWide("Remote folder", state.server.remoteFolder);

		ImGui::Spacing();
		ImGui::SeparatorText("FOLDER TO SEND");

		// The deployment is the answer to where the folder is, so
		// the tool only asks when this session has not made one yet
		if (state.uploadWww.empty())
		{
			if (ImGui::Button("Select the www folder"))
			{
				const std::filesystem::path picked =
					PickFolder(owner, L"Select the www folder");

				if (!picked.empty())
					state.uploadWww = picked;
			}
		}
		else
		{
			ImGui::TextUnformatted(ToUtf8(state.uploadWww.wstring()).c_str());
		}

		ImGui::PushStyleColor(ImGuiCol_Button, Palette::Primary);
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Palette::PrimaryHovered);
		ImGui::PushStyleColor(ImGuiCol_ButtonActive, Palette::PrimaryActive);

		const bool ready = !state.uploadWww.empty() && !state.server.host.empty() &&
			!state.server.user.empty();

		ImGui::BeginDisabled(!ready || state.uploading);

		if (ImGui::Button("Upload", ImVec2(ImGui::GetContentRegionAvail().x, 0.0f)))
			RunUpload(state);

		ImGui::EndDisabled();
		ImGui::PopStyleColor(3);

		// The bar while the files travel, the line when they are
		// over: the two never show together, exactly as above
		if (state.uploading)
		{
			const std::uintmax_t done =
				g_uploadProgress.bytesDone.load(std::memory_order_relaxed);
			const std::uintmax_t total =
				g_uploadProgress.bytesTotal.load(std::memory_order_relaxed);

			const double fraction = (total > 0)
				? static_cast<double>(done) / static_cast<double>(total)
				: 0.0;

			ImGui::ProgressBar(static_cast<float>(fraction),
				ImVec2(ImGui::GetContentRegionAvail().x, 0.0f));
		}
		else if (!state.uploadStatus.empty())
		{
			ImGui::TextColored(
				state.uploadStatusIsError ? Palette::Red : Palette::Green,
				"%s", ToUtf8(state.uploadStatus).c_str());
		}
	}


	// The window has no grip and no maximize box, so its height is
	// the layout's to decide and not the user's: the client area is
	// asked for exactly the height the last row needs, and the frame
	// around it keeps its own. Nothing happens when the two already
	// agree, which is every frame once the layout has settled, so
	// this cannot loop
	void FitWindowHeight(HWND window, float neededHeight)
	{
		RECT outer{};
		GetWindowRect(window, &outer);

		RECT inner{};
		GetClientRect(window, &inner);

		const LONG wanted = static_cast<LONG>(std::ceil(neededHeight));

		if (inner.bottom == wanted)
			return;

		SetWindowPos(window, nullptr, 0, 0, outer.right - outer.left,
			wanted + (outer.bottom - outer.top - inner.bottom),
			SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
	}


	// Everything the window draws, in the order the zones are laid
	// out. The window covers the whole client area and does not
	// scroll away, so the layout is one column from the title to the
	// status line, and the height that column needs comes back for
	// the caller to cut the window to
	float DrawInterface(WindowState& state, HWND owner)
	{
		const ImGuiViewport* viewport = ImGui::GetMainViewport();

		ImGui::SetNextWindowPos(viewport->WorkPos);
		ImGui::SetNextWindowSize(viewport->WorkSize);

		ImGui::Begin("Oddly Deploy Tool", nullptr,
			ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
			ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
			ImGuiWindowFlags_NoSavedSettings);

		// The title is the one place a bigger font is worth asking
		// for: it goes back to the normal size on the next line, so
		// nothing else in the window is scaled twice
		ImGui::SetWindowFontScale(1.7f);
		ImGui::TextColored(Palette::Amber, "Oddly Deployment tool");
		ImGui::SetWindowFontScale(1.0f);

		ImGui::TextColored(Palette::Muted, "'It ain't my fault ! It's that Abe guy !'");
		ImGui::Spacing();

		// The deployment and the upload, each in a tab of its own,
		// so that neither ever crowds the other. Each tab keeps the
		// height it needed, and the window is cut to the taller of
		// the two, so a click on one of them never resizes it
		const float tabTop = ImGui::GetCursorPosY();
		float activeHeight = 0.0f;

		if (ImGui::BeginTabBar("OddlyZones"))
		{
			if (ImGui::BeginTabItem("Deploy"))
			{
				const float start = ImGui::GetCursorPosY();

				DrawRelease(state, owner);
				ImGui::Spacing();

				ImGui::SeparatorText("GAMES");

				for (GameRow& row : state.games)
				{
					DrawGame(row, owner);
					ImGui::Spacing();
				}

				DrawDestination(state, owner);
				ImGui::Spacing();

				ImGui::Separator();
				DrawDeploy(state);
				ImGui::Spacing();

				DrawStatus(state);

				state.deployHeight = ImGui::GetCursorPosY() - start;
				activeHeight = state.deployHeight;

				ImGui::EndTabItem();
			}

			if (ImGui::BeginTabItem("Upload"))
			{
				const float start = ImGui::GetCursorPosY();

				DrawUpload(state, owner);

				state.uploadHeight = ImGui::GetCursorPosY() - start;
				activeHeight = state.uploadHeight;

				ImGui::EndTabItem();
			}

			ImGui::EndTabBar();
		}

		// What the tab bar adds outside the content of a tab is its
		// own row and the margin below it. The rest of the height
		// the window needs is the content of the taller tab, and it
		// is measured after both of them: a line or a bar belongs
		// to this window as much as the zones above, and a row that
		// only appears later has to be counted as well
		const float chrome = ImGui::GetCursorPosY() - tabTop - activeHeight;
		const float tallest = (state.deployHeight > state.uploadHeight)
			? state.deployHeight
			: state.uploadHeight;

		const float needed = tabTop + chrome + tallest +
			ImGui::GetStyle().WindowPadding.y;

		ImGui::End();

		return needed;
	}
} // namespace


// Returns only once the window is gone, because the loop below runs
// until WM_DESTROY posts WM_QUIT. The subsystem of this project has
// to be Windows for it to link: a console entry point would never
// be called
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int)
{
	// The first line, and before anything is created: this tells
	// Windows to hand the window physical pixels at the monitor's
	// own resolution instead of a 96 DPI canvas it then stretches
	// blurry. It also fails silently if a manifest already claimed
	// the process, which is the right answer either way
	ImGui_ImplWin32_EnableDpiAwareness();

	// The pickers are COM objects, and this is the only thing in
	// the tool that needs the apartment. A failure here is not
	// fatal: the pickers would then come back empty and the buttons
	// would simply do nothing
	const bool comReady = SUCCEEDED(
		CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));

	WNDCLASSEXW windowClass = { sizeof(windowClass) };
	windowClass.style = CS_CLASSDC;
	windowClass.lpfnWndProc = WindowProcedure;
	windowClass.hInstance = instance;
	windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
	windowClass.lpszClassName = L"OddlyDeployToolWindow";
	RegisterClassExW(&windowClass);

	// Physical pixels, at 125 percent on the machine this was built
	// on: big enough that the zones do not crowd each other once
	// the style has scaled them up. The style is the plain one minus
	// the grip and the maximize box, so the window is never resized
	// by hand: its height is the layout's to decide below, and its
	// width is the one picked here
	HWND window = CreateWindowW(windowClass.lpszClassName,
		L"ODT v0.2", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU |
		WS_MINIMIZEBOX, 100, 100, 1200, 840,
		nullptr, nullptr, instance, nullptr);

	Renderer renderer;

	if (window == nullptr || !renderer.Init(window))
	{
		MessageBoxW(nullptr,
			L"The window or the graphics device could not be created.",
			L"ODT v0.2", MB_OK | MB_ICONERROR);

		if (window != nullptr)
			DestroyWindow(window);

		UnregisterClassW(windowClass.lpszClassName, instance);

		if (comReady)
			CoUninitialize();

		return 1;
	}

	WindowState state = MakeState();
	state.destination = ExecutableFolder();

	g_renderer = &renderer;

	// The discovery before the first frame, so the window opens
	// with the answers already in place instead of filling itself
	// in while the user reads it
	DiscoverInto(state);

	// One frame while the window is still hidden: the layout is
	// laid out once, the window is cut to the height that layout
	// needs, and only then does it appear. The window cannot be
	// resized by hand, so this is where its size is decided
	renderer.BeginFrame();
	const float needed = DrawInterface(state, window);
	renderer.Present();
	FitWindowHeight(window, needed);

	ShowWindow(window, SW_SHOWDEFAULT);
	UpdateWindow(window);

	bool running = true;

	while (running)
	{
		MSG message;

		while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
		{
			TranslateMessage(&message);
			DispatchMessageW(&message);
			running = message.message != WM_QUIT;
		}

		if (!running)
			break;

		renderer.BeginFrame();
		const float needed = DrawInterface(state, window);
		renderer.Present();

		// The height is checked again because a report line is not
		// there on the first frame: a refused release folder or a
		// refused pick adds a row, and the window follows it
		FitWindowHeight(window, needed);
	}

	// The window is already destroyed by now, WM_DESTROY is what
	// ended the loop. Only the class and the renderer are left.
	//
	// A run that is still going is waited for rather than left
	// behind: the worker only knows the folders it was handed, so
	// it finishes on its own, and a thread left joinable when main
	// returns is a crash
	if (g_deployThread.joinable())
		g_deployThread.join();

	if (g_uploadThread.joinable())
		g_uploadThread.join();

	g_renderer = nullptr;
	renderer.Shutdown();
	UnregisterClassW(windowClass.lpszClassName, instance);

	if (comReady)
		CoUninitialize();

	return 0;
}
