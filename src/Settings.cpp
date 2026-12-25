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
		return Curve::PartAt(muffleFall, a_distance);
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
		if (!loudFall.empty()) {
			return std::clamp(Curve::PartAt(loudFall, a_out), 0.0f, 1.0f) * DoorPart(a_in);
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

		enabled = Integer(main, L"General", L"bEnabled", enabled) != 0;
		language = Word(user, L"General", L"sLanguage", Word(main, L"General", L"sLanguage", language));
		Text::Use(language);
		loader = Integer(main, L"Loader", L"bLoader", loader) != 0;
		reviveActors = Integer(main, L"Loader", L"bReviveActors", reviveActors) != 0;
		stepHavok = Integer(main, L"Loader", L"bStepHavok", stepHavok) != 0;
		animateObjects = Integer(main, L"Loader", L"bAnimateObjects", animateObjects) != 0;
		enterDelay = std::clamp(Number(main, L"Loader", L"fEnterDelay", enterDelay), 0.5f, 60.0f);
		rooms = Integer(main, L"Loader", L"bRooms", rooms) != 0;
		roomDistance = std::clamp(Number(main, L"Loader", L"fRoomDistance", roomDistance), 300.0f, 4000.0f);
		remap = Integer(main, L"Sound", L"bRemap", remap) != 0;
		weatherInSkyDome = Integer(main, L"Sound", L"bWeatherInSkyDome", weatherInSkyDome) != 0;
		ownerRadius = std::clamp(Number(main, L"Sound", L"fOwnerRadius", ownerRadius), 0.0f, 2000.0f);
		roomHalf = std::clamp(Number(main, L"Sound", L"fRoomHalf", roomHalf), 1024.0f, 16384.0f);
		streetReach = std::clamp(Number(main, L"Sound", L"fStreetReach", streetReach.load()), 512.0f, 20000.0f);
		doorNear = std::clamp(Number(main, L"Sound", L"fDoorNear", doorNear.load()), 0.0f, 4000.0f);
		doorFar = std::clamp(Number(main, L"Sound", L"fDoorFar", doorFar.load()), 64.0f, 20000.0f);
		doorFarPart = std::clamp(Number(main, L"Sound", L"fDoorFarPart", doorFarPart.load()), 0.0f, 1.0f);
		talkDistance = std::clamp(Number(main, L"Sound", L"fTalkDistance", talkDistance), 0.0f, 20000.0f);
		footing = std::clamp(Number(main, L"Loader", L"fFooting", footing), 10.0f, 2000.0f);
		logSounds = Integer(main, L"Probe", L"bLogSounds", logSounds) != 0;
		probeFilter = Integer(main, L"Probe", L"bProbeFilter", probeFilter) != 0;
		maxSoundLines = std::clamp(Integer(main, L"Probe", L"iMaxSoundLines", maxSoundLines), 0, 500);
		reportSeconds = std::clamp(Number(main, L"Probe", L"fReportSeconds", reportSeconds), 2.0f, 120.0f);
		ReadSound(main);
		ReadSound(user);
		// The user's file is read over the main one, which a new build overwrites.
		muffleCurve = Word(user, L"Sound", L"sMuffleCurve", Word(main, L"Sound", L"sMuffleCurve", ""s));
		muffleFall = Points(muffleCurve);
		if (!muffleCurve.empty() && muffleFall.empty()) {
			logger::warn("sMuffleCurve '{}' couldn't be read: points are 'distance:part', parted by commas", muffleCurve);
		}
		loudCurve = Word(user, L"Sound", L"sLoudnessCurve", Word(main, L"Sound", L"sLoudnessCurve", ""s));
		loudFall = Points(loudCurve);
		if (!loudCurve.empty() && loudFall.empty()) {
			logger::warn("sLoudnessCurve '{}' couldn't be read: points are 'distance:part', parted by commas", loudCurve);
		}

		std::error_code error;
		logger::info("settings: {}{} | loader {} revive {} havok {} animate {} delay {:.1f} rooms {} within {:.0f} | remap {} heard {} street {:.2f} room {:.2f} steps {:.2f} speech {:.2f} work {:.2f} ambience {:.2f} weather {:.2f} | "
					 "muffled above {:.0f} Hz over {} point(s), loudness over {} point(s){}, reverb {:.2f}/{:.2f}/{:.2f}/{:.2f} steps/speech/work/ambience | owner {:.0f} room half {:.0f} talk {:.0f} footing {:.0f} | filter probe {}",
			std::filesystem::exists(main, error) ? "INI found" : "no INI, defaults", std::filesystem::exists(user, error) ? " + user file" : "", loader, reviveActors, stepHavok, animateObjects,
			enterDelay, rooms, roomDistance, remap, streetHeard.load(), streetVolume.load(), roomVolume.load(), stepsVolume.load(), speechVolume.load(), workVolume.load(), ambienceVolume.load(), weatherVolume.load(), muffleHz.load(),
			muffleFall.size(), loudFall.size(), loudFall.empty() ? std::format(" (to {:.0f}, or the sound's own reach where longer)", streetReach.load()) : ""s, reverbSteps.load(), reverbSpeech.load(), reverbWork.load(), reverbAmbience.load(), ownerRadius, roomHalf, talkDistance, footing, probeFilter);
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
		muffleCurve = Word(main, L"Sound", L"sMuffleCurve", ""s);
		muffleFall = Points(muffleCurve);
		loudCurve = Word(main, L"Sound", L"sLoudnessCurve", ""s);
		loudFall = Points(loudCurve);
	}

	bool Settings::SaveSound() const
	{
		const auto user = File(kUserFile);
		auto       temporary = user;
		temporary += L".tmp";
		std::ofstream file(temporary, std::ios::trunc);
		file << "; Written by the menu of Exterior Sound Bridge, read over ExteriorSoundBridge.ini.\n"
			 << std::format("[General]\nsLanguage={}\n", language)
			 << "[Sound]\n"
			 << std::format("bStreetHeard={:d}\nfStreetVolume={:.3f}\nfRoomVolume={:.3f}\nfStepsLevel={:.3f}\nfSpeechLevel={:.3f}\nfWorkVolume={:.3f}\nfAmbienceVolume={:.3f}\nfWeatherVolume={:.3f}\n"
							"fMuffleHz={:.0f}\nfReverb={:.3f}\nfReverbSteps={:.3f}\nfReverbSpeech={:.3f}\nfReverbWork={:.3f}\nfReverbAmbience={:.3f}\n",
					streetHeard.load(), streetVolume.load(), roomVolume.load(), stepsVolume.load(), speechVolume.load(), workVolume.load(), ambienceVolume.load(), weatherVolume.load(), muffleHz.load(), reverb.load(),
					reverbSteps.load(), reverbSpeech.load(), reverbWork.load(), reverbAmbience.load())
			 // The menu doesn't set the curve, but this file is the only place it survives a build.
			 << std::format("sMuffleCurve={}\nsLoudnessCurve={}\n", muffleCurve, loudCurve);
		file.close();
		if (!file || !::MoveFileExW(temporary.c_str(), user.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
			logger::error("the menu's settings weren't saved (error {})", ::GetLastError());
			std::error_code error;
			std::filesystem::remove(temporary, error);
			return false;
		}
		return true;
	}
}
