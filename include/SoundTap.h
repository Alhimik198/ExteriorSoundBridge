#pragma once

// Listens to every sound the game plays (vtable of BSXAudio2GameSound) while a space behind a door
// is kept alive, moves that space's sounds to the player's side of the door and muffles them there.
// "There" is the space behind the door, "here" the player's: indoors the street and the room, in the
// street the room and the street.
namespace ESB
{
	// How the space behind a door maps onto the player's: a turn about the vertical axis that
	// lays the far side of the door onto the near one.
	struct DoorMapping
	{
		RE::NiPoint3 there;  // the far door (x, y), height of the floor before it
		RE::NiPoint3 here;   // the same on the player's side
		float        sine = 0.0f, cosine = 1.0f;

		[[nodiscard]] RE::NiPoint3 ToHere(const RE::NiPoint3& a_point) const;
		[[nodiscard]] RE::NiPoint3 ToThere(const RE::NiPoint3& a_point) const;
	};

	// The space there, x and y only: the street's 3x3 cells or a square round a room's door.
	struct Footprint
	{
		float minX = 0.0f, minY = 0.0f, maxX = 0.0f, maxY = 0.0f;

		[[nodiscard]] bool Contains(const RE::NiPoint3& a_point) const;
	};

	namespace SoundTap
	{
		struct Playing
		{
			std::uintptr_t                 key = 0;
			std::uint64_t                  resource = 0;
			std::uint32_t                  type = 0;
			std::uint32_t                  durationMs = 0;
			const RE::BSISoundCategory*    category = nullptr;
			const RE::BSISoundOutputModel* output = nullptr;
			RE::NiPoint3                   first, last;  // as the engine gave them, unmapped
			std::uint32_t                  positions = 0;
			bool                           played = false, remapped = false;
			// What the wall was letting through when it was taken, and its part of the room's echo;
			// zero for a sound that isn't the far space's.
			float                          muffleHz = 0.0f, reverb = 0.0f, level = 0.0f;
			bool                           voiceKnown = false;
			std::uint32_t                  voiceFlags = 0, voiceChannels = 0, voiceRate = 0;
			std::chrono::steady_clock::time_point started, touched;
		};

		// Street sounds the engine asked about by their place, before any of them is made.
		struct Early
		{
			std::uint32_t impacts = 0;  // footsteps and hits
			std::uint32_t made = 0;     // those that got a sound
			std::uint32_t checks = 0;   // in earshot?
			std::uint32_t heard = 0;    // yes
		};

		void Install();
		// The engine drops footsteps, hits and animation sounds by distance before they are made; in
		// the street's coordinates all of them are out of earshot. False: not the expected code.
		bool  InstallEarly();
		Early TakeEarly();

		// While sounds are moved. The place here of one from there; none if it isn't from there.
		std::optional<RE::NiPoint3> ToHere(const RE::NiPoint3& a_there);
		// a_place, here, as seen by someone at a_there; none if they aren't there.
		std::optional<RE::NiPoint3> ToThere(const RE::NiPoint3& a_there, const RE::NiPoint3& a_place);
		// Main thread, before Install: the categories of fire, water and the like.
		void SetAmbience(std::unordered_set<const RE::BSISoundCategory*> a_categories);
		// Main thread, every frame: the muffling and the reverberation as set in the menu.
		void UpdateTone();
		// How many sounds of the street are held muffled now.
		std::size_t Muffled();

		// a_remap false: listened to only. a_room: a room heard from the street.
		void Start(const std::optional<Footprint>& a_there, const DoorMapping& a_mapping, bool a_remap, bool a_room);
		// The space there goes: what starts from here on isn't its any more. What was heard stays to be taken.
		void Pause();
		void Stop();
		// Main thread: sounds played at least a_settle ago, each handed out once.
		std::vector<Playing> Take(std::chrono::milliseconds a_settle);
		std::uint32_t        TakePositionless();
	}
}
