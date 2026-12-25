#pragma once

#include "Cells.h"

// Our own street loader: the 3x3 exterior cells round a door kept attached under a private scene
// while the player is indoors, their people in the high process, their physics stepped. Nothing is
// drawn and nothing is moved: the street stays in its own coordinates.
//
// Adapted from SeamlessSkyrim (src/Portal/RemoteCell.cpp, NpcTravel.cpp), GPL-3.0-or-later.
// Main thread only.
namespace ESB
{
	class Street
	{
	public:
		static Street& Get();

		// Checks every hook site first and installs either all hooks or none.
		bool               InstallHooks();
		[[nodiscard]] bool HooksInstalled() const { return hooksInstalled; }

		// Begins loading the cells round (a_x, a_y); a cell a frame from Update.
		void Begin(RE::TESWorldSpace* a_world, std::int32_t a_x, std::int32_t a_y);
		void Update(float a_delta);
		void StepAtEndOfFrame();
		void Release(std::string_view a_reason);
		// Before a save is loaded or the world is torn down.
		void LetGoOfWorld(std::string_view a_reason);
		// Outdoors: persistent references we let go of hung back into their cells.
		void HangHandedPersistent();

		[[nodiscard]] bool Active() const { return phase != Phase::kIdle; }
		[[nodiscard]] bool Live() const { return phase == Phase::kLive && ready; }
		[[nodiscard]] bool Stepping() const { return groundFound; }
		[[nodiscard]] bool Holds(const RE::TESObjectCELL* a_cell) const;

		Cells::Timing      TakeTiming() { return std::exchange(timing, {}); }
		[[nodiscard]] auto CellCount() const { return cells.size(); }

	private:
		enum class Phase
		{
			kIdle,
			kReading,
			kAttaching,
			kLive
		};

		struct Stilled
		{
			RE::NiPointer<RE::NiAVObject>           object;
			RE::NiPointer<RE::bhkNiCollisionObject> collision;
			std::uint32_t                           flags;
			bool                                    asleep;
		};

		struct Footing
		{
			RE::NiPoint3 place;
			bool         held = false;
		};

		bool AttachOne(RE::TESObjectCELL* a_cell);
		void FindPersistent();
		void QueuePersistent();
		void AdoptPersistent(RE::TESObjectCELL* a_cell);
		void StillLooseObjects(RE::TESObjectCELL* a_cell);
		void RestoreStilled();
		void KeepOnGround();
		bool GroundUnderStreet() const;
		void CheckReady(float a_delta);

		Phase                                    phase = Phase::kIdle;
		RE::TESWorldSpace*                       world = nullptr;
		std::vector<std::pair<std::int16_t, std::int16_t>> wanted;  // the door's cell first
		std::size_t                              next = 0;
		std::vector<RE::TESObjectCELL*>          read;
		RE::NiPointer<RE::ShadowSceneNode>       scene;
		std::vector<RE::TESObjectCELL*>          cells;
		std::vector<RE::TESObjectCELL*>          landPending;

		std::vector<RE::NiPointer<RE::TESObjectREFR>> persistentRefs, persistentActors;
		std::unordered_map<const RE::TESObjectCELL*, std::vector<RE::FormID>> persistentByCell;
		std::unordered_set<RE::FormID>           persistentQueued, persistentLoadTried;
		std::vector<RE::NiPointer<RE::NiAVObject>> borrowed;
		std::vector<RE::FormID>                  handed;  // outlives the street, see HangHandedPersistent

		std::vector<Stilled>                     stilled;
		std::unordered_map<RE::FormID, Footing>  footings;
		std::unordered_map<RE::FormID, int>      heldTimes;   // how often each was left without ground
		std::unordered_map<RE::FormID, int>      letGoTimes;  // and how often the ground came back

		std::size_t roundNext = 0;
		float       roundTimer = 0.0f;
		float       quietSeconds = 0.0f, stuckSeconds = 0.0f, groundTimer = 0.0f;
		int         lastQueued = 0;
		bool        ready = false, groundFound = false, stepDue = false, everAttached = false, hooksInstalled = false;
		int         adoptedLights = 0;
		Cells::Timing timing;
	};
}
