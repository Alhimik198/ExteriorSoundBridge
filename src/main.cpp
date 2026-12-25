#include "Director.h"
#include "Menu.h"
#include "Settings.h"

// Exterior Sound Bridge
// Copyright (C) 2026 Alhimik. Street loader adapted from SeamlessSkyrim (OneManMonkeySquad).
// Free software under the GNU General Public License, version 3 or later; see LICENSE.

namespace
{
	void InitializeLog()
	{
		const auto folder = logger::log_directory();
		if (!folder) {
			return;
		}
		const auto      path = *folder / "ExteriorSoundBridge.log"sv;
		std::error_code error;
		std::filesystem::rename(path, *folder / "ExteriorSoundBridge.prev.log"sv, error);
		auto log = std::make_shared<spdlog::logger>("ExteriorSoundBridge"s, std::make_shared<spdlog::sinks::basic_file_sink_mt>(path.string(), true));
		log->set_level(spdlog::level::info);
		// A probe: after a crash the last line written is the one that matters. It costs a flush to
		// disk on every line of sound, so it goes back to warn once this stops being a probe.
		log->flush_on(spdlog::level::info);
		spdlog::set_default_logger(std::move(log));
		spdlog::set_pattern("[%H:%M:%S.%e] [%l] %v"s);
	}

	void OnMessage(SKSE::MessagingInterface::Message* a_message)
	{
		switch (a_message->type) {
		case SKSE::MessagingInterface::kPostLoad:
			ESB::Menu::Register();
			break;
		case SKSE::MessagingInterface::kDataLoaded:
			ESB::Director::Install();
			break;
		case SKSE::MessagingInterface::kPreLoadGame:
			ESB::Director::OnPreLoadGame();
			break;
		// No kPreLoadGame comes for a new game: without this one it began on the state of the last.
		case SKSE::MessagingInterface::kNewGame:
			ESB::Director::OnResetGame("a new game begins");
			break;
		default:
			break;
		}
	}
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	try {
		InitializeLog();
	} catch (const std::exception&) {
		// Without a log the plugin still runs.
	}
	SKSE::InitInfo init{};
	init.log = false;
	init.trampoline = true;
	init.trampolineSize = 1024;
	SKSE::Init(a_skse, init);

	logger::info("Exterior Sound Bridge {} (probe), Skyrim {}", ESB_VERSION_STRING, a_skse->RuntimeVersion().string());
	ESB::Settings::Get().Load();
	return SKSE::GetMessagingInterface()->RegisterListener(OnMessage);
}
