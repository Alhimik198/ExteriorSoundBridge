#pragma once

// What the street's loader and the room's have in common: a cell attached under a private scene
// while the player is in another space. Main thread.
// Adapted from SeamlessSkyrim (src/Portal/RemoteCell.cpp, NpcTravel.cpp), GPL-3.0-or-later.
namespace ESB::Cells
{
	using Clock = std::chrono::steady_clock;

	struct Timing
	{
		float         stepMax = 0.0f, stepSum = 0.0f, updateMax = 0.0f, updateSum = 0.0f;
		std::uint32_t steps = 0, updates = 0;

		void Step(float a_ms)
		{
			stepMax = std::max(stepMax, a_ms);
			stepSum += a_ms;
			++steps;
		}
		void Update(float a_ms)
		{
			updateMax = std::max(updateMax, a_ms);
			updateSum += a_ms;
			++updates;
		}
	};

	[[nodiscard]] float              Ms(Clock::time_point a_since);
	[[nodiscard]] RE::NiNode*        Cell3D(const RE::TESObjectCELL* a_cell);
	[[nodiscard]] RE::TESObjectCELL* PlayerCell();
	// References whose 3D is still with the engine's loader.
	[[nodiscard]] int                Queued(const RE::TESObjectCELL* a_cell);

	// Attached under a_scene, not under the engine's; its people raised to the high process if the
	// settings say so. Returns how many lights were kept out of the player's space.
	int  Attach(RE::TESObjectCELL* a_cell, RE::ShadowSceneNode* a_scene);
	void Detach(RE::TESObjectCELL* a_cell);
	// Our own attach or detach is running: asked by the hooks.
	[[nodiscard]] bool Attaching();
	[[nodiscard]] bool Detaching();

	void RaiseToHigh(RE::Actor* a_actor);
	void RaiseEveryone(RE::TESObjectCELL* a_cell);
	void AnimateReferences(RE::TESObjectCELL* a_cell);
	// The per-frame step of a Havok world the player isn't in; at the end of the frame only.
	void Step(RE::bhkWorld* a_world);
}
