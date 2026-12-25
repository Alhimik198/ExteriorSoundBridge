#pragma once

#include "Cells.h"

// The other direction: the interior behind a door kept attached under a private scene while the
// player is in the street. The engine's own cell loader reads it, on its own threads.
//
// Adapted from SeamlessSkyrim (src/Portal/Preload.cpp, RemoteCell.cpp), GPL-3.0-or-later.
// Main thread only.
namespace ESB
{
	class Room
	{
	public:
		static Room& Get();

		// One hook of its own; false: not the expected code, rooms stay off.
		bool InstallHooks();

		// a_door: the room's side of the door.
		void Begin(RE::TESObjectCELL* a_cell, const RE::NiPoint3& a_door);
		// a_nearness: 1 at the door in the street, 0 where the room is let go of.
		void Update(float a_delta, float a_nearness);
		void StepAtEndOfFrame();
		void Release(std::string_view a_reason);

		// Every frame, whatever the player's space: a light is made as its reference's 3D loads, in
		// the player's light scene. Those of rooms only read into memory are taken out of it.
		void DropStrayLights();

		[[nodiscard]] bool Active() const { return phase != Phase::kIdle; }
		[[nodiscard]] bool Live() const { return phase == Phase::kLive && ready; }
		[[nodiscard]] bool Holds(const RE::TESObjectCELL* a_cell) const { return a_cell && a_cell == attached; }
		Cells::Timing      TakeTiming() { return std::exchange(timing, {}); }
		// Couldn't be loaded a moment ago.
		[[nodiscard]] bool Refused(const RE::TESObjectCELL* a_cell) const;

	private:
		enum class Phase
		{
			kIdle,
			kReading,
			kLive
		};

		void Fail(std::string_view a_reason);
		void AttachNow();
		void UpdateTone(float a_nearness);
		void StopTone();

		Phase                              phase = Phase::kIdle;
		RE::TESObjectCELL*                 room = nullptr;
		RE::TESObjectCELL*                 attached = nullptr;  // room, once it is attached
		RE::NiPoint3                       door;
		RE::NiPointer<RE::ShadowSceneNode> scene;
		float                              seconds = 0.0f, stuckSeconds = 0.0f, quietSeconds = 0.0f, raiseTimer = 0.0f;
		int                                lastQueued = 0, asked = 0;
		bool                               ready = false, stepDue = false, hooksInstalled = false, everRead = false;

		RE::BSSoundHandle tone;  // the acoustic space's own loop: a tavern's hum, a cave's drone
		float             toneVolume = -1.0f;
		bool              toneTried = false;

		// Each door that let us down, with when. One slot was enough for two doors to clear each
		// other's refusal in turn, on a market street where doors stand side by side.
		std::unordered_map<RE::FormID, Cells::Clock::time_point> refused;
		Cells::Timing            timing;
	};
}
