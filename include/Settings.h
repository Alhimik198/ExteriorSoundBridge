#pragma once

#include <memory>

// Read from ExteriorSoundBridge.ini, which is never written. What the menu changes goes to
// ExteriorSoundBridge.user.ini, read over it.
namespace ESB
{
	struct Settings
	{
		// How far each slider may go. Every kind now gets the same room to grow that footsteps had
		// from the start: a street sound arrives with the gain it was authored for, which is meant
		// for standing next to it, and there was nothing to raise it with -- work and the ambience
		// stopped at 1.00, which is "leave it as it is". The two trims multiply the kind's own, so
		// the most the plugin can ask for is sixteen times, and clipping is the player's to hear.
		static constexpr float kKindMost = 8.0f;   // one kind of sound
		static constexpr float kTrimMost = 2.0f;   // the street or the room as a whole
		static constexpr float kStepsMost = kKindMost, kSpeechMost = kKindMost;

		std::string language = "English";  // anything beginning with ru is Russian

		// All of these are in the menu now, so all of them are written by the thread that draws the
		// frame while game threads read them. Plain bools and floats would have been a data race on
		// every one; most are read every frame.
		std::atomic<bool>  enabled = true;
		std::atomic<bool>  loader = true;          // our own street loader (off by itself next to Open World and the like)
		std::atomic<bool>  reviveActors = true;    // street NPCs into the high process
		std::atomic<bool>  stepHavok = true;       // street physics, once ground is found
		std::atomic<bool>  animateObjects = true;  // animated street objects (mills, fires)
		std::atomic<float> enterDelay = 2.0f;      // seconds in a space before the one behind the door is loaded
		std::atomic<bool>  rooms = true;           // the other direction: the room behind the nearest door heard in the street
		std::atomic<float> roomDistance = 1500.0f; // how near to the door it is loaded
		std::atomic<bool>  remap = true;           // street sounds moved to the interior door's side

		// Distances that used to be nailed into the code.
		std::atomic<float> ownerRadius = 200.0f;    // a sound this close to someone is taken for theirs
		std::atomic<float> roomHalf = 6144.0f;      // half the square round a door that counts as its room
		std::atomic<float> talkDistance = 3000.0f;  // nearer than this the player is, two street NPCs may talk
		std::atomic<float> footing = 100.0f;        // how far under someone of the street ground is still looked for

		std::atomic<bool>  logSounds = true;
		std::atomic<bool>  probeFilter = false;        // watch XAudio2's own filter calls (answered in 0.5.2, off by default)
		std::atomic<bool>  weatherInSkyDome = true;    // play our weather even in an interior that shows a sky dome
		std::atomic<int>   maxSoundLines = 40;         // per report
		std::atomic<float> reportSeconds = 10.0f;

		// What each of these may be set to from the menu.
		static constexpr float kReachMost = 20000.0f, kDoorMost = 8000.0f, kRoomHalfMost = 16384.0f;

		// How the street sounds indoors: changed in the menu, read by the sound threads.
		std::atomic<bool>  streetHeard = true;     // off: the same room without the street, to compare
		std::atomic<float> streetVolume = 1.0f;    // a trim over all of it but the weather
		std::atomic<float> roomVolume = 1.0f;      // the same trim for a room heard from the street
		std::atomic<float> stepsVolume = 4.0f;     // footsteps and hits: the game itself plays NPCs' at 0.175
		std::atomic<float> speechVolume = 2.5f;
		std::atomic<float> workVolume = 3.0f;      // people's work, animals, doors
		std::atomic<float> ambienceVolume = 3.0f;  // fire, water and the like
		std::atomic<float> weatherVolume = 2.0f;   // the weather outside by the door, 0 = off
		std::atomic<float> muffleHz = 900.0f;      // what the wall lets through at the door, below this
		std::atomic<float> reverb = 0.2f;          // of the room's reverberation: the default of the four below
		// How much of the room's reverberation each kind is given.
		std::atomic<float> reverbSteps = 0.2f, reverbSpeech = 0.2f, reverbWork = 0.2f, reverbAmbience = 0.2f;

		// Both curves together, and never changed once made: the audio thread reads them inside
		// SetPositionHook while the main thread may be rereading the INI, and a vector reassigned
		// under a reader frees the very buffer being walked. So a whole new one is built aside and
		// put in with one atomic store; a reader that holds the old one keeps it alive until it is
		// done. This is also what lets the curves be reread without leaving the game.
		//
		// muffle: pairs of "distance:part", the part a multiplier of muffleHz. One point, or none,
		// is the same muffling at any distance. loud: the same points for how loudness falls on the
		// way out from the door. Each keeps the text it was written as, so that saving the menu's
		// settings doesn't drop it.
		struct Curves
		{
			std::vector<std::pair<float, float>> muffle, loud;
			std::string                          muffleText, loudText;
		};
		[[nodiscard]] std::shared_ptr<const Curves> CurvesNow() const { return curves.load(std::memory_order_acquire); }
		// a_out: from the door out to the sound. a_in: from the player in to the door. a_reach: the
		// sound's own, 0 if it has none. The points, where given, shape the way out only.
		[[nodiscard]] float LoudPart(float a_out, float a_in, float a_reach) const;

		// The two below stand in for the old muffleCurve/loudCurve fields.
		[[nodiscard]] std::string MuffleCurveText() const { return CurvesNow()->muffleText; }
		[[nodiscard]] std::string LoudCurveText() const { return CurvesNow()->loudText; }

		// The way in, from the doorway to the player: full until fDoorNear, down to fDoorFarPart at
		// fDoorFar and no further. The weather has always faded this way; the rest of the street
		// did not fade at all, which is why standing by the door sounded like standing across the
		// room. Shared now, so that the two keep step.
		[[nodiscard]] float DoorPart(float a_distance) const;
		std::atomic<float> doorNear = 128.0f;
		std::atomic<float> doorFar = 2500.0f;
		std::atomic<float> doorFarPart = 0.4f;

		// How far the street carries in, when the points are empty. The sound's own reach is used
		// instead where it asks for more.
		std::atomic<float> streetReach = 6144.0f;
		// Straight between the points, held at the ends.
		[[nodiscard]] float MufflePart(float a_distance) const;

		static Settings& Get();
		void             Load();
		// Into the user's file. False: not written.
		bool SaveSound() const;
		// Back to the main INI.
		void ResetSound();

		// Builds a whole new pair aside and puts it in with one store. Public: the menu sets them.
		void SetCurves(std::string a_muffle, std::string a_loud);

	private:
		void ReadSound(const std::filesystem::path& a_file);
		void ReadOthers(const std::filesystem::path& a_main, const std::filesystem::path& a_user);

		std::atomic<std::shared_ptr<const Curves>> curves{ std::make_shared<const Curves>() };
	};
}
