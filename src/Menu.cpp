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

		// A tick saves at once: there is nothing to drag, so nothing to let go of.
		void Check(const char* a_label, std::atomic<bool>& a_value, const char* a_tip = nullptr)
		{
			bool value = a_value;
			if (ImGui::Checkbox(a_label, &value)) {
				a_value = value;
				Save();
			}
			Tip(a_tip);
		}

		void Whole(const char* a_label, std::atomic<int>& a_value, int a_min, int a_max, const char* a_tip = nullptr)
		{
			int value = a_value;
			if (ImGui::SliderInt(a_label, &value, a_min, a_max, "%d")) {
				a_value = std::clamp(value, a_min, a_max);
			}
			if (ImGui::IsItemDeactivatedAfterEdit()) {
				Save();
			}
			Tip(a_tip);
		}

		// The two curves, as text. Each keeps its own buffer between frames, filled from the setting
		// the first time and from then on whatever is being typed; the pair is handed over whole once
		// the field is left, since a half-typed curve would be read by the audio thread at once.
		void Written(const char* a_label, bool a_loudness, const char* a_tip = nullptr)
		{
			static char forMuffle[256]{};
			static char forLoud[256]{};
			char* const buffer = a_loudness ? forLoud : forMuffle;
			ImGui::InputText(a_label, buffer, 256);
			if (ImGui::IsItemDeactivatedAfterEdit()) {
				SKSE::GetTaskInterface()->AddTask([] {
					Settings::Get().SetCurves(forMuffle, forLoud);
					Settings::Get().SaveSound();
				});
			} else if (!ImGui::IsItemActive()) {
				// Filled from the setting while this field isn't the one being typed in, so that
				// "back to the INI" shows up here too. After the field, because IsItemActive asks
				// about the last widget put up, and before it that would be the one above.
				const auto  held = Settings::Get().CurvesNow();
				const auto& text = a_loudness ? held->loudText : held->muffleText;
				if (text != buffer) {
					std::snprintf(buffer, 256, "%s", text.c_str());
				}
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

			Slider(say.reverbAll, settings.reverb, 0.0f, 1.0f, "%.2f", nullptr, "echoAll");

			ImGui::SeparatorText(say.groupDistance);
			Slider(say.streetReach, settings.streetReach, 512.0f, Settings::kReachMost, "%.0f", say.streetReachTip);
			Slider(say.doorNear, settings.doorNear, 0.0f, 4000.0f, "%.0f", say.doorNearTip);
			Slider(say.doorFar, settings.doorFar, 64.0f, Settings::kDoorMost, "%.0f");
			Slider(say.doorFarPart, settings.doorFarPart, 0.0f, 1.0f, "%.2f", say.doorFarPartTip);
			Slider(say.roomHalf, settings.roomHalf, 1024.0f, Settings::kRoomHalfMost, "%.0f");
			Slider(say.ownerRadius, settings.ownerRadius, 0.0f, 2000.0f, "%.0f");
			Slider(say.talkDistance, settings.talkDistance, 0.0f, Settings::kReachMost, "%.0f");

			ImGui::SeparatorText(say.groupCurves);
			Written(say.muffleCurve, false, say.muffleCurveTip);
			Written(say.loudCurve, true, say.muffleCurveTip);

			ImGui::SeparatorText(say.groupStreet);
			Check(say.loaderOn, settings.loader, say.loaderOnTip);
			Check(say.reviveActors, settings.reviveActors);
			Check(say.stepHavok, settings.stepHavok);
			Check(say.animateObjects, settings.animateObjects);
			Slider(say.footing, settings.footing, 10.0f, 2000.0f, "%.0f");
			Slider(say.enterDelay, settings.enterDelay, 0.5f, 60.0f, "%.1f s");
			Check(say.roomsOn, settings.rooms, say.roomsOnTip);
			Slider(say.roomDistance, settings.roomDistance, 300.0f, 4000.0f, "%.0f");
			Check(say.remapOn, settings.remap, say.remapOnTip);
			Check(say.weatherInSkyDome, settings.weatherInSkyDome, say.weatherInSkyDomeTip);

			ImGui::SeparatorText(say.groupProbe);
			Check(say.logSounds, settings.logSounds);
			Whole(say.maxSoundLines, settings.maxSoundLines, 0, 500);
			Slider(say.reportSeconds, settings.reportSeconds, 2.0f, 120.0f, "%.0f s");
			Check(say.probeFilter, settings.probeFilter, say.probeFilterTip);

			ImGui::TextWrapped("%s", say.nextDoorNote);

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
