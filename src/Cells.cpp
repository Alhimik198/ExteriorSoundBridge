#include "Cells.h"

#include "LightScene.h"
#include "Settings.h"

// Adapted from SeamlessSkyrim (src/Portal/RemoteCell.cpp, NpcTravel.cpp), GPL-3.0-or-later.
namespace ESB::Cells
{
	namespace
	{
		// Read from hooks the engine fires inside the calls below, so not plain bools; and set
		// through a guard, so that a call which leaves another way can't leave one standing.
		std::atomic<bool> attaching = false;  // our own attach of a cell is running
		std::atomic<bool> detaching = false;  // our own detach

		struct While
		{
			explicit While(std::atomic<bool>& a_flag) :
				flag(a_flag) { flag.store(true, std::memory_order_relaxed); }
			~While() { flag.store(false, std::memory_order_relaxed); }
			While(const While&) = delete;
			While& operator=(const While&) = delete;
			std::atomic<bool>& flag;
		};
	}

	bool Attaching() { return attaching.load(std::memory_order_relaxed); }
	bool Detaching() { return detaching.load(std::memory_order_relaxed); }

	float Ms(Clock::time_point a_since)
	{
		return std::chrono::duration<float, std::milli>(Clock::now() - a_since).count();
	}

	RE::NiNode* Cell3D(const RE::TESObjectCELL* a_cell)
	{
		auto* loaded = a_cell ? a_cell->GetRuntimeData().loadedData : nullptr;
		return loaded ? loaded->cell3D.get() : nullptr;
	}

	RE::TESObjectCELL* PlayerCell()
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		return player ? player->GetParentCell() : nullptr;
	}

	int Queued(const RE::TESObjectCELL* a_cell)
	{
		const auto* loaded = a_cell->GetRuntimeData().loadedData;
		return loaded ? static_cast<int>(loaded->queuedRefCount) + static_cast<int>(loaded->criticalQueuedRefCount) : 1;
	}

	// Not for someone already in the high process: MoveToHigh looks up again what their hands
	// hold and passes over bows; an archer in a fight never let an arrow go after it.
	void RaiseToHigh(RE::Actor* a_actor)
	{
		if (a_actor->IsPlayerRef() || a_actor->IsDead() || a_actor->IsDisabled()) {
			return;
		}
		auto* process = a_actor->GetActorRuntimeData().currentProcess;
		if (!process || !process->InHighProcess()) {
			a_actor->MoveToHigh();
		}
	}

	void RaiseEveryone(RE::TESObjectCELL* a_cell)
	{
		std::vector<RE::Actor*> actors;  // raised outside the walk over the cell's references
		a_cell->ForEachReference([&](RE::TESObjectREFR* a_ref) {
			if (auto* actor = a_ref ? a_ref->As<RE::Actor>() : nullptr) {
				actors.push_back(actor);
			}
			return RE::BSContainer::ForEachResult::kContinue;
		});
		std::ranges::for_each(actors, RaiseToHigh);
	}

	// What the engine does each frame for its own cells' animated references.
	void AnimateReferences(RE::TESObjectCELL* a_cell)
	{
		static REL::Relocation<void (*)(RE::TESObjectCELL*)> animate{ REL::RelocationID(18469, 18900) };
		static REL::Relocation<const float*>                 frameTime{ REL::RelocationID(514188, 400333) };
		animate(a_cell);
		// A cell on its way out, or not yet filled in, has none: the same check the rest of this
		// file makes. Without it the walk below was a crash waiting for the wrong moment.
		const auto* loaded = a_cell->GetRuntimeData().loadedData;
		if (!loaded) {
			return;
		}
		for (const auto& handle : loaded->unk040) {
			const auto ref = handle.get();
			if (auto* object = ref ? ref->Get3D2() : nullptr) {
				RE::NiUpdateData data{ *frameTime, RE::NiUpdateData::Flag::kNone };
				reinterpret_cast<std::uint32_t&>(data.flags) = 2;
				object->UpdateSelectedDownwardPass(data, 0);
			}
		}
	}

	int Attach(RE::TESObjectCELL* a_cell, RE::ShadowSceneNode* a_scene)
	{
		static REL::Relocation<bool (*)(RE::TESObjectCELL*)>               loadTempData{ REL::RelocationID(18637, 19111) };
		static REL::Relocation<void (*)(RE::TESObjectCELL*, RE::NiNode*)>  attachCell{ REL::RelocationID(18518, 18976) };
		static REL::Relocation<std::uint8_t (*)(RE::TESObjectCELL*, bool)> finishAttach{ REL::RelocationID(18594, 19063) };

		auto*      worldScene = RE::BSShaderManager::State::GetSingleton().shadowSceneNode[0];
		auto*      worldGraph = worldScene ? worldScene->GetRuntimeData().portalGraph : nullptr;
		const auto lightsBefore = LightScene::WorldLights();

		loadTempData(a_cell);
		{
			const While running(attaching);
			attachCell(a_cell, a_scene);
			finishAttach(a_cell, true);
		}
		if (worldScene) {
			worldScene->SetPortalGraph(worldGraph);
		}
		if (Settings::Get().reviveActors) {
			RaiseEveryone(a_cell);
		}
		const int adopted = LightScene::Adopt(a_scene);

		// The player's space's lights that went missing in the attach, put back.
		if (worldScene) {
			const auto kept = LightScene::WorldLights();
			int        restored = 0;
			for (const auto& light : lightsBefore) {
				if (std::ranges::find(kept, light) == kept.end() && !LightScene::LightUnder(light.get(), a_scene)) {
					worldScene->AddLight(light.get());
					++restored;
				}
			}
			if (restored) {
				logger::info("cells: {} light(s) of the player's space put back after an attach", restored);
			}
		}
		return adopted;
	}

	void Detach(RE::TESObjectCELL* a_cell)
	{
		static REL::Relocation<void (*)(RE::TESObjectCELL*, bool)> detach{ REL::RelocationID(18655, 19130) };
		{
			const While running(detaching);
			detach(a_cell, true);
		}
		// The engine takes a cell's grass off as the grid moves on; this one isn't in the grid.
		if (auto* grass = a_cell->IsInteriorCell() ? nullptr : RE::BGSGrassManager::GetSingleton()) {
			grass->RemoveCellGrass(a_cell);
		}
	}

	void Step(RE::bhkWorld* a_world)
	{
		// bhkWorld vfunc 0x32.
		const auto* vtable = *reinterpret_cast<const std::uintptr_t* const*>(a_world);
		reinterpret_cast<void (*)(RE::bhkWorld*, std::uint32_t)>(vtable[0x32])(a_world, 0);
	}
}
