#include "Settings.h"

#include "Curve.h"
#include "Text.h"

namespace ESB
{
	namespace
	{
		constexpr auto kMainFile = L"ExteriorSoundBridge.ini";
		constexpr auto kUserFile = L"ExteriorSoundBridge.user.ini";

		std::filesystem::path File(const wchar_t* a_name)
		{
			// A path may be longer than MAX_PATH, and a truncated one would read nothing and say
			// nothing about it.
			std::wstring exe(MAX_PATH, L'\0');
			for (int tries = 0; tries < 4; ++tries) {
				const auto written = ::GetModuleFileNameW(nullptr, exe.data(), static_cast<DWORD>(exe.size()));
				if (written > 0 && written < exe.size()) {
					exe.resize(written);
					return std::filesystem::path(exe).parent_path() / L"Data" / L"SKSE" / L"Plugins" / a_name;
				}
				exe.resize(exe.size() * 2);
			}
			return std::filesystem::path(L"Data") / L"SKSE" / L"Plugins" / a_name;
		}

		int Integer(const std::filesystem::path& a_file, const wchar_t* a_section, const wchar_t* a_key, int a_default)
		{
			return static_cast<int>(::GetPrivateProfileIntW(a_section, a_key, a_default, a_file.c_str()));
		}

		std::string Word(const std::filesystem::path& a_file, const wchar_t* a_section, const wchar_t* a_key, const std::string& a_default)
		{
			wchar_t text[256]{};  // room for a curve of points, not just a word
			::GetPrivateProfileStringW(a_section, a_key, L"", text, 256, a_file.c_str());
			const std::wstring_view wide(text);
			if (wide.empty()) {
				return a_default;
			}
			std::string narrow(wide.size(), '\0');
			std::transform(wide.begin(), wide.end(), narrow.begin(), [](wchar_t a_char) { return a_char < 128 ? static_cast<char>(a_char) : '?'; });
			return narrow;
		}

		// Whether the file itself says anything under the key: an absent one must not be taken
		// for a value, or reading the user's file over the main one would undo it.
		bool Has(const std::filesystem::path& a_file, const wchar_t* a_section, const wchar_t* a_key)
		{
			wchar_t text[8]{};
			::GetPrivateProfileStringW(a_section, a_key, L"", text, 8, a_file.c_str());
			return text[0] != L'\0';
		}

		float Number(const std::filesystem::path& a_file, const wchar_t* a_section, const wchar_t* a_key, float a_default)
		{
			wchar_t text[64]{};
			::GetPrivateProfileStringW(a_section, a_key, L"", text, 64, a_file.c_str());
			wchar_t*    end = nullptr;
			const float value = std::wcstof(text, &end);
			return end != text && std::isfinite(value) ? value : a_default;
		}
	}

	float Settings::MufflePart(float a_distance) const
	{
		return Curve::PartAt(CurvesNow()->muffle, a_distance);
	}


	float Settings::DoorPart(float a_distance) const
	{
		// Not "near" and "far": both are macros out of Windows.h, as Speech found out the hard way.
		const float close = doorNear.load(), distant = doorFar.load(), part = doorFarPart.load();
		const float away = distant > close ? std::clamp((a_distance - close) / (distant - close), 0.0f, 1.0f) : 0.0f;
		return 1.0f - away * (1.0f - part);
	}

	float Settings::LoudPart(float a_out, float a_in, float a_reach) const
	{
		const auto held = CurvesNow();
		if (!held->loud.empty()) {
			return std::clamp(Curve::PartAt(held->loud, a_out), 0.0f, 1.0f) * DoorPart(a_in);
		}
		// Straight to nothing at the far edge of the street we load -- or at the sound's own reach
		// where that asks for more, so nothing is cut shorter than it was authored to carry.
		//
		// The sound's own reach alone was tried in 0.5.1 and proved the wrong yardstick: it is the
		// reach of a sound standing where it was placed, and we have moved it to the door. An ember
		// loop carries 800 and a footstep 2750, while the street is three cells across, so 39% of
		// street sounds came out at a flat zero, and no slider could do anything about it.
		const float reach = std::max(streetReach.load(), a_reach);
		const float out = reach > 0.0f ? std::clamp(1.0f - a_out / reach, 0.0f, 1.0f) : 1.0f;
		return out * DoorPart(a_in);
	}

	Settings& Settings::Get()
	{
		static Settings settings;
		return settings;
	}

	namespace
	{
		std::vector<std::pair<float, float>> Points(const std::string& a_text) { return Curve::Read(a_text); }
	}

	void Settings::SetCurves(std::string a_muffle, std::string a_loud)
	{
		auto made = std::make_shared<Curves>();
		made->muffle = Points(a_muffle);
		made->loud = Points(a_loud);
		if (!a_muffle.empty() && made->muffle.empty()) {
			logger::warn("sMuffleCurve '{}' couldn't be read: points are 'distance:part', parted by commas", a_muffle);
		}
		if (!a_loud.empty() && made->loud.empty()) {
			logger::warn("sLoudnessCurve '{}' couldn't be read: points are 'distance:part', parted by commas", a_loud);
		}
		made->muffleText = std::move(a_muffle);
		made->loudText = std::move(a_loud);
		// Whole and finished before anyone can see it.
		curves.store(std::move(made), std::memory_order_release);
	}

	// Everything the menu shows that isn't in the [Sound] group that ReadSound covers. a_user is
	// read over a_main; ResetSound passes the main file as both, to put the menu back to it.
	void Settings::ReadOthers(const std::filesystem::path& a_main, const std::filesystem::path& a_user)
	{
		const auto& main = a_main;
		const auto& user = a_user;
		enabled = Integer(user, L"General", L"bEnabled", Integer(main, L"General", L"bEnabled", enabled)) != 0;
		loader = Integer(user, L"Loader", L"bLoader", Integer(main, L"Loader", L"bLoader", loader)) != 0;
		reviveActors = Integer(user, L"Loader", L"bReviveActors", Integer(main, L"Loader", L"bReviveActors", reviveActors)) != 0;
		stepHavok = Integer(user, L"Loader", L"bStepHavok", Integer(main, L"Loader", L"bStepHavok", stepHavok)) != 0;
		animateObjects = Integer(user, L"Loader", L"bAnimateObjects", Integer(main, L"Loader", L"bAnimateObjects", animateObjects)) != 0;
		enterDelay = std::clamp(Number(user, L"Loader", L"fEnterDelay", Number(main, L"Loader", L"fEnterDelay", enterDelay)), 0.5f, 60.0f);
		rooms = Integer(user, L"Loader", L"bRooms", Integer(main, L"Loader", L"bRooms", rooms)) != 0;
		roomDistance = std::clamp(Number(user, L"Loader", L"fRoomDistance", Number(main, L"Loader", L"fRoomDistance", roomDistance)), 300.0f, 4000.0f);
		remap = Integer(user, L"Sound", L"bRemap", Integer(main, L"Sound", L"bRemap", remap)) != 0;
		weatherInSkyDome = Integer(user, L"Sound", L"bWeatherInSkyDome", Integer(main, L"Sound", L"bWeatherInSkyDome", weatherInSkyDome)) != 0;
		ownerRadius = std::clamp(Number(user, L"Sound", L"fOwnerRadius", Number(main, L"Sound", L"fOwnerRadius", ownerRadius)), 0.0f, 2000.0f);
		roomHalf = std::clamp(Number(user, L"Sound", L"fRoomHalf", Number(main, L"Sound", L"fRoomHalf", roomHalf)), 1024.0f, 16384.0f);
		streetReach = std::clamp(Number(user, L"Sound", L"fStreetReach", Number(main, L"Sound", L"fStreetReach", streetReach.load())), 512.0f, 20000.0f);
		doorNear = std::clamp(Number(user, L"Sound", L"fDoorNear", Number(main, L"Sound", L"fDoorNear", doorNear.load())), 0.0f, 4000.0f);
		doorFar = std::clamp(Number(user, L"Sound", L"fDoorFar", Number(main, L"Sound", L"fDoorFar", doorFar.load())), 64.0f, 20000.0f);
		doorFarPart = std::clamp(Number(user, L"Sound", L"fDoorFarPart", Number(main, L"Sound", L"fDoorFarPart", doorFarPart.load())), 0.0f, 1.0f);
		talkDistance = std::clamp(Number(user, L"Sound", L"fTalkDistance", Number(main, L"Sound", L"fTalkDistance", talkDistance)), 0.0f, 20000.0f);
		footing = std::clamp(Number(user, L"Loader", L"fFooting", Number(main, L"Loader", L"fFooting", footing)), 10.0f, 2000.0f);
		logSounds = Integer(user, L"Probe", L"bLogSounds", Integer(main, L"Probe", L"bLogSounds", logSounds)) != 0;
		probeFilter = Integer(user, L"Probe", L"bProbeFilter", Integer(main, L"Probe", L"bProbeFilter", probeFilter)) != 0;
		maxSoundLines = std::clamp(Integer(user, L"Probe", L"iMaxSoundLines", Integer(main, L"Probe", L"iMaxSoundLines", maxSoundLines)), 0, 500);
		reportSeconds = std::clamp(Number(user, L"Probe", L"fReportSeconds", Number(main, L"Probe", L"fReportSeconds", reportSeconds)), 2.0f, 120.0f);
	}

	void Settings::ReadSound(const std::filesystem::path& a_file)
	{
		const auto read = [&](const wchar_t* a_key, std::atomic<float>& a_value, float a_min, float a_max) {
			a_value = std::clamp(Number(a_file, L"Sound", a_key, a_value), a_min, a_max);
		};
		streetHeard = Integer(a_file, L"Sound", L"bStreetHeard", streetHeard) != 0;
		read(L"fStreetVolume", streetVolume, 0.0f, kTrimMost);
		read(L"fRoomVolume", roomVolume, 0.0f, kTrimMost);
		// Named anew in 0.2.0: what was saved under the old names was of another scale.
		read(L"fStepsLevel", stepsVolume, 0.0f, kStepsMost);
		read(L"fSpeechLevel", speechVolume, 0.0f, kSpeechMost);
		read(L"fWorkVolume", workVolume, 0.0f, kKindMost);
		read(L"fAmbienceVolume", ambienceVolume, 0.0f, kKindMost);
		read(L"fWeatherVolume", weatherVolume, 0.0f, kKindMost);
		read(L"fMuffleHz", muffleHz, 100.0f, 8000.0f);
		read(L"fReverb", reverb, 0.0f, 1.0f);
		// Each kind falls back to the one value above, which is read first -- but only where this
		// file sets it. Otherwise reading the user's file would undo the four of the main one.
		if (Has(a_file, L"Sound", L"fReverb")) {
			reverbSteps = reverbSpeech = reverbWork = reverbAmbience = reverb.load();
		}
		read(L"fReverbSteps", reverbSteps, 0.0f, 1.0f);
		read(L"fReverbSpeech", reverbSpeech, 0.0f, 1.0f);
		read(L"fReverbWork", reverbWork, 0.0f, 1.0f);
		read(L"fReverbAmbience", reverbAmbience, 0.0f, 1.0f);
	}

	void Settings::Load()
	{
		const auto main = File(kMainFile);
		const auto user = File(kUserFile);

		language = Word(user, L"General", L"sLanguage", Word(main, L"General", L"sLanguage", language));
		Text::Use(language);
		ReadOthers(main, user);
		ReadSound(main);
		ReadSound(user);
		// The user's file is read over the main one, which a new build overwrites.
		SetCurves(Word(user, L"Sound", L"sMuffleCurve", Word(main, L"Sound", L"sMuffleCurve", ""s)),
			Word(user, L"Sound", L"sLoudnessCurve", Word(main, L"Sound", L"sLoudnessCurve", ""s)));

		std::error_code error;
		const auto      shown = CurvesNow();
		logger::info("settings: {}{} | loader {} revive {} havok {} animate {} delay {:.1f} rooms {} within {:.0f} | remap {} heard {} street {:.2f} room {:.2f} steps {:.2f} speech {:.2f} work {:.2f} ambience {:.2f} weather {:.2f} | "
					 "muffled above {:.0f} Hz over {} point(s), loudness over {} point(s){}, reverb {:.2f}/{:.2f}/{:.2f}/{:.2f} steps/speech/work/ambience | owner {:.0f} room half {:.0f} talk {:.0f} footing {:.0f} | filter probe {}",
			std::filesystem::exists(main, error) ? "INI found" : "no INI, defaults", std::filesystem::exists(user, error) ? " + user file" : "", loader.load(), reviveActors.load(), stepHavok.load(), animateObjects.load(),
			enterDelay.load(), rooms.load(), roomDistance.load(), remap.load(), streetHeard.load(), streetVolume.load(), roomVolume.load(), stepsVolume.load(), speechVolume.load(), workVolume.load(), ambienceVolume.load(), weatherVolume.load(), muffleHz.load(),
			shown->muffle.size(), shown->loud.size(), shown->loud.empty() ? std::format(" (to {:.0f}, or the sound's own reach where longer)", streetReach.load()) : ""s, reverbSteps.load(), reverbSpeech.load(), reverbWork.load(), reverbAmbience.load(), ownerRadius.load(), roomHalf.load(), talkDistance.load(), footing.load(), probeFilter.load());
	}

	void Settings::ResetSound()
	{
		const Settings defaults;
		streetHeard = defaults.streetHeard.load();
		streetVolume = defaults.streetVolume.load();
		roomVolume = defaults.roomVolume.load();
		stepsVolume = defaults.stepsVolume.load();
		speechVolume = defaults.speechVolume.load();
		workVolume = defaults.workVolume.load();
		ambienceVolume = defaults.ambienceVolume.load();
		weatherVolume = defaults.weatherVolume.load();
		muffleHz = defaults.muffleHz.load();
		reverb = defaults.reverb.load();
		reverbSteps = defaults.reverbSteps.load();
		reverbSpeech = defaults.reverbSpeech.load();
		reverbWork = defaults.reverbWork.load();
		reverbAmbience = defaults.reverbAmbience.load();
		const auto main = File(kMainFile);
		ReadSound(main);
		// The main file as both, so nothing of the user's own is read back in.
		ReadOthers(main, main);
		SetCurves(Word(main, L"Sound", L"sMuffleCurve", ""s), Word(main, L"Sound", L"sLoudnessCurve", ""s));
	}

	bool Settings::SaveSound() const
	{
		// Key by key, through Windows' own INI writer, instead of writing the file afresh. Written
		// afresh it used to take everything else in the file with it: fStreetReach, fDoorFar and
		// the rest live in this file too, and the first touch of a slider in the menu wiped them.
		// This way comments and keys the menu knows nothing about are left exactly as they were.
		const auto user = File(kUserFile);
		const auto held = CurvesNow();
		bool       written = true;
		const auto put = [&](const wchar_t* a_section, const wchar_t* a_key, const std::string& a_value) {
			const auto wide = std::wstring(a_value.begin(), a_value.end());
			if (!::WritePrivateProfileStringW(a_section, a_key, wide.c_str(), user.c_str())) {
				written = false;
			}
		};
		put(L"General", L"sLanguage", language);
		put(L"General", L"bEnabled", std::format("{:d}", enabled.load()));
		for (const auto& [key, value] : std::initializer_list<std::pair<const wchar_t*, std::string>>{
				 { L"bLoader", std::format("{:d}", loader.load()) },
				 { L"bReviveActors", std::format("{:d}", reviveActors.load()) },
				 { L"bStepHavok", std::format("{:d}", stepHavok.load()) },
				 { L"bAnimateObjects", std::format("{:d}", animateObjects.load()) },
				 { L"fFooting", std::format("{:.0f}", footing.load()) },
				 { L"fEnterDelay", std::format("{:.1f}", enterDelay.load()) },
				 { L"bRooms", std::format("{:d}", rooms.load()) },
				 { L"fRoomDistance", std::format("{:.0f}", roomDistance.load()) } }) {
			put(L"Loader", key, value);
		}
		for (const auto& [key, value] : std::initializer_list<std::pair<const wchar_t*, std::string>>{
				 { L"bLogSounds", std::format("{:d}", logSounds.load()) },
				 { L"bProbeFilter", std::format("{:d}", probeFilter.load()) },
				 { L"iMaxSoundLines", std::format("{}", maxSoundLines.load()) },
				 { L"fReportSeconds", std::format("{:.0f}", reportSeconds.load()) } }) {
			put(L"Probe", key, value);
		}
		for (const auto& [key, value] : std::initializer_list<std::pair<const wchar_t*, std::string>>{
				 { L"bStreetHeard", std::format("{:d}", streetHeard.load()) },
				 { L"fStreetVolume", std::format("{:.3f}", streetVolume.load()) },
				 { L"fRoomVolume", std::format("{:.3f}", roomVolume.load()) },
				 { L"fStepsLevel", std::format("{:.3f}", stepsVolume.load()) },
				 { L"fSpeechLevel", std::format("{:.3f}", speechVolume.load()) },
				 { L"fWorkVolume", std::format("{:.3f}", workVolume.load()) },
				 { L"fAmbienceVolume", std::format("{:.3f}", ambienceVolume.load()) },
				 { L"fWeatherVolume", std::format("{:.3f}", weatherVolume.load()) },
				 { L"fMuffleHz", std::format("{:.0f}", muffleHz.load()) },
				 { L"fReverb", std::format("{:.3f}", reverb.load()) },
				 { L"fReverbSteps", std::format("{:.3f}", reverbSteps.load()) },
				 { L"fReverbSpeech", std::format("{:.3f}", reverbSpeech.load()) },
				 { L"fReverbWork", std::format("{:.3f}", reverbWork.load()) },
				 { L"fReverbAmbience", std::format("{:.3f}", reverbAmbience.load()) },
				 // The menu doesn't set these, but this file is the only place they survive a build.
				 { L"bRemap", std::format("{:d}", remap.load()) },
				 { L"bWeatherInSkyDome", std::format("{:d}", weatherInSkyDome.load()) },
				 { L"fOwnerRadius", std::format("{:.0f}", ownerRadius.load()) },
				 { L"fRoomHalf", std::format("{:.0f}", roomHalf.load()) },
				 { L"fStreetReach", std::format("{:.0f}", streetReach.load()) },
				 { L"fDoorNear", std::format("{:.0f}", doorNear.load()) },
				 { L"fDoorFar", std::format("{:.0f}", doorFar.load()) },
				 { L"fDoorFarPart", std::format("{:.2f}", doorFarPart.load()) },
				 { L"fTalkDistance", std::format("{:.0f}", talkDistance.load()) },
				 { L"sMuffleCurve", held->muffleText },
				 { L"sLoudnessCurve", held->loudText } }) {
			put(L"Sound", key, value);
		}
		if (!written) {
			logger::error("the menu's settings weren't saved (error {})", ::GetLastError());
		}
		return written;
	}
}
