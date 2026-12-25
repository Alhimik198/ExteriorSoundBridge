#include "Weather.h"

#include "Settings.h"

namespace ESB::Weather
{
	namespace
	{
		struct Loop
		{
			RE::FormID        sound = 0;
			RE::BSSoundHandle handle;
			float             volume = -1.0f;
		};
		// A weather has a loop or a few; while the weather changes, both weathers'.
		std::vector<Loop>              loops;
		std::unordered_set<RE::FormID> refused;  // the engine built no sound: not tried again in this room

		// Full by the door, fading to a part of that far into the room: rain is heard through a roof too.
		constexpr float         kVolumeStep = 0.01f;
		constexpr std::uint16_t kFadeOutMs = 500;
		// As the sky builds its weather sounds (ID 26264).
		constexpr std::uint32_t kSoundFlags = 0x80A;

		using SoundType = RE::TESWeather::SoundType;

		// As the sky's sound update has it (ID 26235), with its constants: precipitation has a place in
		// the change of weather where it begins and ends, other loops go over with the weather itself.
		float Amount(const RE::Sky* a_sky, const RE::TESWeather* a_weather, SoundType a_type)
		{
			constexpr float kPerStep = 0.0039176475f;  // a little under 1/255: a begin of 255 doesn't divide by 0
			const float     pct = std::clamp(a_sky->currentWeatherPct, 0.0f, 1.0f);
			const bool      current = a_weather == a_sky->currentWeather;
			if (a_type != SoundType::kPrecip) {
				return current ? pct : 1.0f - pct;
			}
			if (current) {
				const float begin = static_cast<std::uint8_t>(a_weather->data.precipitationBeginFadeIn) * kPerStep;
				return pct >= begin ? (pct - begin) / (1.0f - begin) : 0.0f;
			}
			const float end = static_cast<std::uint8_t>(a_weather->data.precipitationEndFadeOut) * kPerStep + 0.001f;
			return pct < end ? 1.0f - pct / end : 0.0f;
		}

		// A weather's sound can be a compound one too, which has no conditions of its own.
		RE::BGSStandardSoundDef* Standard(RE::BGSSoundDescriptorForm* a_sound)
		{
			return skyrim_cast<RE::BGSStandardSoundDef*>(a_sound->soundDescriptor);
		}

		// The sound plays where the door outside stands: audio mods keep outdoor rain to IsInInterior == 0.
		bool HeardOutside(RE::BGSSoundDescriptorForm* a_sound, RE::TESObjectREFR* a_outside)
		{
			auto* standard = Standard(a_sound);
			return !standard || !standard->conditions || standard->conditions->IsTrue(a_outside, a_outside);
		}
	}

	// The engine judges the conditions on the player when it builds the sound, and only then.
	// Judged on the door outside already, they are left out of the build.
	bool BuildUnjudged(RE::BSSoundHandle& a_handle, RE::BGSSoundDescriptorForm* a_sound)
	{
		auto*      standard = Standard(a_sound);
		auto*      kept = standard ? std::exchange(standard->conditions, nullptr) : nullptr;
		const bool built = RE::BSAudioManager::GetSingleton()->GetSoundHandle(a_handle, a_sound, kSoundFlags);
		if (standard) {
			standard->conditions = kept;
		}
		return built && a_handle.IsValid();
	}

	// Why nothing is playing, for the report. Both this and Describe() are the main thread's.
	std::string why = "not started";

	void Update(const RE::NiPoint3& a_door, RE::TESObjectREFR* a_outside)
	{
		auto*       sky = RE::Sky::GetSingleton();
		const auto& settings = Settings::Get();
		const float loudest = settings.streetHeard ? settings.weatherVolume.load() : 0.0f;
		// An interior that shows the sky plays the weather itself.
		// An interior that shows the sky is taken to play the weather itself. With a sky dome only
		// that is a guess, and in this build's Whiterun every interior had one and none of them
		// played anything: bWeatherInSkyDome=1 plays ours there anyway, to settle it by ear.
		const bool domeIsTheirs = !settings.weatherInSkyDome && sky && sky->mode == RE::Sky::Mode::kSkyDomeOnly;
		if (!sky || !a_outside || loudest <= 0.0f || domeIsTheirs || sky->mode == RE::Sky::Mode::kFull) {
			why = !sky                                     ? "no sky" :
			      !a_outside                               ? "nothing outside to hear it from" :
			      loudest <= 0.0f                          ? "the weather slider is at nothing" :
			      domeIsTheirs                             ? "the game's own sky dome -- bWeatherInSkyDome=1 plays ours anyway" :
			                                                 "the player is out under the real sky";
			Stop();
			return;
		}
		// The same way in that every other street sound now fades along: fDoorNear to fDoorFar.
		const float distance = RE::PlayerCharacter::GetSingleton()->GetPosition().GetDistance(a_door);
		const float heard = loudest * settings.DoorPart(distance);

		struct Wanted
		{
			RE::BGSSoundDescriptorForm* sound;
			float                       volume;
		};
		std::vector<Wanted> wanted;
		for (auto* weather : { sky->currentWeather, sky->lastWeather != sky->currentWeather ? sky->lastWeather : nullptr }) {
			if (!weather) {
				continue;
			}
			for (const auto* entry : weather->sounds) {
				// Thunder is single claps, set off by the sky with its lightning.
				if (!entry || entry->type == SoundType::kThunder) {
					continue;
				}
				auto* sound = RE::TESForm::LookupByID<RE::BGSSoundDescriptorForm>(entry->soundFormID);
				if (!sound || refused.contains(sound->GetFormID()) || !HeardOutside(sound, a_outside)) {
					continue;
				}
				// The same loop in both weathers plays once, as loud as the louder (the sky's way).
				auto it = std::ranges::find(wanted, sound, &Wanted::sound);
				if (it == wanted.end()) {
					it = wanted.insert(wanted.end(), Wanted{ sound, 0.0f });
				}
				it->volume = std::max(it->volume, Amount(sky, weather, entry->type.get()) * heard);
			}
		}
		std::erase_if(loops, [&](Loop& a_loop) {
			const auto it = std::ranges::find(wanted, a_loop.sound, [](const Wanted& a_wanted) { return a_wanted.sound->GetFormID(); });
			if (it != wanted.end() && it->volume > 0.0f && a_loop.handle.IsValid()) {
				return false;
			}
			a_loop.handle.FadeOutAndRelease(kFadeOutMs);
			return true;
		});
		if (wanted.empty()) {
			why = "this weather has no looping sound we can play";
		}
		for (const auto& [sound, volume] : wanted) {
			if (volume <= 0.0f) {
				continue;
			}
			auto it = std::ranges::find(loops, sound->GetFormID(), &Loop::sound);
			if (it == loops.end()) {
				Loop loop;
				loop.sound = sound->GetFormID();
				if (!BuildUnjudged(loop.handle, sound)) {
					refused.insert(loop.sound);
					logger::warn("weather: the engine built no sound for {:08X}", loop.sound);
					continue;
				}
				it = loops.insert(loops.end(), loop);
			}
			if (std::abs(it->volume - volume) >= kVolumeStep) {
				it->handle.SetVolume(volume);
				it->volume = volume;
			}
			if (!it->handle.IsPlaying()) {
				it->handle.Play();
			}
		}
	}

	void Stop()
	{
		for (auto& loop : loops) {
			loop.handle.FadeOutAndRelease(kFadeOutMs);
		}
		loops.clear();
		refused.clear();
	}

	std::string Describe()
	{
		const auto* sky = RE::Sky::GetSingleton();
		const auto* weather = sky ? sky->currentWeather : nullptr;
		std::string text = std::format("weather {:08X} {:.2f} sky mode {}", weather ? weather->GetFormID() : 0, sky ? sky->currentWeatherPct : 0.0f,
			sky ? static_cast<int>(sky->mode.get()) : -1);
		if (loops.empty()) {
			text += std::format(", silent: {}", why);
		}
		for (const auto& loop : loops) {
			text += std::format(", {:08X} volume {:.2f}{}", loop.sound, loop.volume, loop.handle.IsPlaying() ? "" : " silent");
		}
		return text;
	}
}
