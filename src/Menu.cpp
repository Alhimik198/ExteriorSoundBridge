#include "Menu.h"

#include "Director.h"
#include "Settings.h"
#include "Text.h"

// The header finds the framework's DLL with a narrow-or-wide macro and a wide name. Only here: it
// defines ImGui's functions.
#pragma push_macro("GetModuleHandle")
#undef GetModuleHandle
#define GetModuleHandle GetModuleHandleW
#pragma warning(push, 0)
#include "SKSEMenuFramework.h"
#pragma warning(pop)
#pragma pop_macro("GetModuleHandle")

// Drawn on the thread that ends the frame: the game's objects aren't touched here.
namespace ESB::Menu
{
	namespace
	{
		void Save()
		{
			SKSE::GetTaskInterface()->AddTask([] { Settings::Get().SaveSound(); });
		}

		// On the main thread, so that the file is written where the rest of the settings are.
		void Choose(std::string a_language)
		{
			SKSE::GetTaskInterface()->AddTask([language = std::move(a_language)] {
				Settings::Get().language = language;
				Text::Use(language);
				Settings::Get().SaveSound();
			});
		}

		void Tip(const char* a_text)
		{
			if (a_text && ImGui::IsItemHovered()) {
				ImGui::SetTooltip("%s", a_text);
			}
		}

		// Heard while it is dragged, saved once it is let go. a_seed: for a label that repeats, since
		// ImGui makes a widget's identity out of its label and would otherwise drag both at once.
		// What follows ## is identity alone and is not shown.
		void Slider(const char* a_label, std::atomic<float>& a_value, float a_min, float a_max, const char* a_format, const char* a_tip = nullptr, const char* a_seed = nullptr)
		{
			const std::string label = a_seed ? std::format("{}##{}", a_label, a_seed) : std::string(a_label);
			float             value = a_value;
			if (ImGui::SliderFloat(label.c_str(), &value, a_min, a_max, a_format) && std::isfinite(value)) {
				a_value = std::clamp(value, a_min, a_max);
			}
			if (ImGui::IsItemDeactivatedAfterEdit()) {
				Save();
			}
			Tip(a_tip);
		}

		void __stdcall RenderSound()
		{
			const auto& say = Text::Now();
			auto&       settings = Settings::Get();
			bool        heard = settings.streetHeard;
			if (ImGui::Checkbox(say.heard, &heard)) {
				settings.streetHeard = heard;
				Save();
			}
			Tip(say.heardTip);

			ImGui::TextWrapped("%s", say.freezeNote);
			ImGui::SeparatorText(say.groupVolume);
			Slider(say.street, settings.streetVolume, 0.0f, Settings::kTrimMost, "%.2f", say.streetTip);
			Slider(say.room, settings.roomVolume, 0.0f, Settings::kTrimMost, "%.2f", say.roomTip);
			Slider(say.steps, settings.stepsVolume, 0.0f, Settings::kStepsMost, "%.2f", say.stepsTip);
			Slider(say.speech, settings.speechVolume, 0.0f, Settings::kSpeechMost, "%.2f");
			Slider(say.work, settings.workVolume, 0.0f, Settings::kKindMost, "%.2f", say.workTip);
			Slider(say.ambience, settings.ambienceVolume, 0.0f, Settings::kKindMost, "%.2f");
			Slider(say.weather, settings.weatherVolume, 0.0f, Settings::kKindMost, "%.2f");

			ImGui::SeparatorText(say.groupWall);
			Slider(say.muffle, settings.muffleHz, 100.0f, 8000.0f, "%.0f", say.muffleTip);

			// The labels here are the volume group's own, so each is given a seed of its own.
			ImGui::SeparatorText(say.reverb);
			Slider(say.steps, settings.reverbSteps, 0.0f, 1.0f, "%.2f", say.reverbTip, "echoSteps");
			Slider(say.speech, settings.reverbSpeech, 0.0f, 1.0f, "%.2f", nullptr, "echoSpeech");
			Slider(say.work, settings.reverbWork, 0.0f, 1.0f, "%.2f", nullptr, "echoWork");
			Slider(say.ambience, settings.reverbAmbience, 0.0f, 1.0f, "%.2f", nullptr, "echoAmbience");

			ImGui::SeparatorText(say.groupLanguage);
			const bool russian = &say == &Text::kRussian;
			if (ImGui::RadioButton("English", !russian)) {
				Choose("English");
			}
			ImGui::SameLine();
			if (ImGui::RadioButton("Русский", russian)) {
				Choose("Russian");
			}

			ImGui::Separator();
			if (ImGui::Button(say.reset)) {
				// Not here: this runs on the thread that presents the frame, and ResetSound reads
				// the INI some fifteen times over.
				SKSE::GetTaskInterface()->AddTask([] {
					Settings::Get().ResetSound();
					Settings::Get().SaveSound();
				});
			}
		}

		void Row(const char* a_name, const std::string& a_value)
		{
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			ImGui::Text("%s", a_name);
			ImGui::TableNextColumn();
			ImGui::Text("%s", a_value.c_str());
		}

		void __stdcall RenderStatus()
		{
			const auto& say = Text::Now();
			const auto  status = Director::GetStatus();
			if (ImGui::BeginTable("state", 2)) {
				Row(say.rowMode, status.mode);
				Row(say.rowBehind, status.street);
				Row(say.rowMuffled, std::to_string(status.muffled));
				Row(say.rowCrowd, std::format("{} / {} / {}", status.with3D, status.high, status.moving));
				Row(say.rowSteps, std::format("{} / {}", status.stepsMade, status.steps));
				Row(say.rowLines, std::to_string(status.lines));
				Row(say.rowTalks, std::format("{} / {}", status.talksNear, status.talks));
				Row(say.rowCost, std::format("{:.2f}", status.frameMs));
				ImGui::EndTable();
			}
			ImGui::TextWrapped("%s", status.weather.c_str());

			ImGui::SeparatorText(say.groupLastSounds);
			if (ImGui::BeginTable("sounds", 3)) {
				ImGui::TableSetupColumn(say.columnSound);
				ImGui::TableSetupColumn(say.columnOwner);
				ImGui::TableSetupColumn(say.columnDistance);
				ImGui::TableHeadersRow();
				for (const auto& sound : status.sounds) {
					Row(sound.name.c_str(), sound.owner);
					ImGui::TableNextColumn();
					ImGui::Text("%.0f / %.0f", sound.distance, sound.limit);
				}
				ImGui::EndTable();
			}
		}
	}

	void Register()
	{
		// Loaded after us: the handle the header took at our own load is null.
		menuFramework = ::GetModuleHandleW(L"SKSEMenuFramework");
		if (!menuFramework) {
			logger::info("menu: no SKSE Menu Framework, set by the INI");
			return;
		}
		SKSEMenuFramework::SetSection("Exterior Sound Bridge");
		SKSEMenuFramework::AddSectionItem(Text::Now().pageSound, RenderSound);
		SKSEMenuFramework::AddSectionItem(Text::Now().pageState, RenderStatus);
		logger::info("menu: registered");
	}
}
