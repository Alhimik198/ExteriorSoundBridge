#include "Street.h"

#include "Director.h"

#include "Cells.h"
#include "Hooks.h"
#include "LightScene.h"
#include "Pristine.h"
#include "Room.h"
#include "Settings.h"
#include "SoundTap.h"

// Adapted from SeamlessSkyrim (src/Portal/RemoteCell.cpp, NpcTravel.cpp, Travel.cpp,
// PortalManager.cpp), GPL-3.0-or-later. IDs in comments are AE's.
namespace ESB
{
	namespace
	{
		using CellState = RE::TESObjectCELL::CellState;
		using ForEach = RE::BSContainer::ForEachResult;
		using namespace Cells;

		constexpr float kCellSize = 4096.0f;
		constexpr int   kRadius = 1;             // 3x3 cells
		constexpr float kQuietSeconds = 1.5f;    // load queues empty for so long: loaded
		constexpr float kStuckSeconds = 5.0f;    // queues that don't move for so long count as empty
		constexpr float kRoundSeconds = 0.25f;   // how often the cells are looked over

		// The engine's own current cells are never taken.
		bool Attachable(const RE::TESObjectCELL* a_cell)
		{
			if (!a_cell || a_cell == PlayerCell() || a_cell->IsInteriorCell()) {
				return false;
			}
			const auto state = a_cell->cellState.get();
			return state != CellState::kAttached && state != CellState::kAttaching && state != CellState::kDetaching;
		}

		std::uint64_t CellKey(std::int32_t a_x, std::int32_t a_y)
		{
			return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(a_x)) << 32) | static_cast<std::uint32_t>(a_y);
		}

		std::uint64_t CellKeyAt(const RE::NiPoint3& a_pos)
		{
			return CellKey(static_cast<std::int32_t>(std::floor(a_pos.x / kCellSize)), static_cast<std::int32_t>(std::floor(a_pos.y / kCellSize)));
		}

		void BuildLand(RE::TESObjectCELL* a_cell)
		{
			a_cell->GetRuntimeData().cellLand->LoadVertices(true, true);
			// The attach adds the land's collision, but this land wasn't built then.
			static REL::Relocation<void (*)(RE::TESObjectCELL*)> addLandCollision{ REL::RelocationID(18537, 18996) };
			addLandCollision(a_cell);
		}

		RE::hkpRigidBody* RigidOf(RE::bhkNiCollisionObject* a_collision)
		{
			auto* body = a_collision->body ? a_collision->body->AsBhkRigidBody() : nullptr;
			return body ? body->GetRigidBody() : nullptr;
		}

		bool Asleep(const RE::hkpRigidBody* a_rigid)
		{
			return a_rigid->simulationIsland && !a_rigid->simulationIsland->activeMark;
		}

		RE::bhkNiCollisionObject* CollisionOf(RE::NiAVObject* a_object)
		{
			return a_object->collisionObject ? netimmerse_cast<RE::bhkNiCollisionObject*>(a_object->collisionObject.get()) : nullptr;
		}

		// A worldspace's Havok world reaches ±73728 units round a centre that the engine moves with
		// the player, for the world it steps. Nobody moves it for the street.
		void Recenter(RE::bhkWorld* a_world, RE::TESObjectCELL* a_cell)
		{
			static REL::Relocation<bool (*)(RE::bhkWorld*, const RE::hkVector4&)> recenter{ REL::RelocationID(76759, 78632) };
			const auto* at = a_cell->GetCoordinates();
			const float scale = RE::bhkWorld::GetWorldScale();
			recenter(a_world, RE::hkVector4((at->cellX + 0.5f) * kCellSize * scale, (at->cellY + 0.5f) * kCellSize * scale, 0.0f, 0.0f));
		}

		// a_actor: their own collision group, or the ray ends on their own body.
		bool GroundBelow(RE::bhkWorld* a_world, const RE::NiPoint3& a_pos, float a_depth, RE::Actor* a_actor = nullptr)
		{
			const float     scale = RE::bhkWorld::GetWorldScale();
			RE::bhkPickData pick;
			pick.rayInput.from = RE::hkVector4(a_pos.x * scale, a_pos.y * scale, (a_pos.z + 50.0f) * scale, 0.0f);
			pick.rayInput.to = RE::hkVector4(a_pos.x * scale, a_pos.y * scale, (a_pos.z - a_depth) * scale, 0.0f);
			if (a_actor) {
				a_actor->GetCharController()->GetCollisionFilterInfo(pick.rayInput.filterInfo);
			}
			pick.rayInput.filterInfo.SetCollisionLayer(RE::COL_LAYER::kCharController);
			RE::BSReadLockGuard lock(a_world->worldLock);
			return a_world->PickObject(pick) && pick.rayOutput.HasHit();
		}

		// ---- hooks ---------------------------------------------------------------------------

		// The engine's attach installs the cell's room graph in the world's light scene, which then
		// culls the interior with the street's rooms and drops all of its lights.
		struct AttachGraphHook
		{
			static void Thunk(RE::ShadowSceneNode* a_scene, RE::BSPortalGraph* a_graph)
			{
				if (!Attaching()) {
					func(a_scene, a_graph);
				}
			}
			static inline REL::Relocation<decltype(Thunk)> func;
		};

		// Attach and detach look a cell's large references up in the player's worldspace: none
		// indoors, a crash. Looked up in the cell's own.
		struct LargeRefCellHook
		{
			static constexpr std::array<std::uint8_t, 6> kEntry{ 0x4C, 0x8B, 0xDC, 0x57, 0x41, 0x54 };

			static void Thunk(void* a_largeRefs, RE::TESObjectCELL* a_cell, bool a_attached)
			{
				// Put back, not cleared: a call of this nested in another on the same thread left
				// the outer one looking the worldspace up in nothing at all.
				auto* const outer = std::exchange(cell, a_cell);
				original(a_largeRefs, a_cell, a_attached);
				cell = outer;
			}

			// Reached from inside the call above, where cell is ours -- and from anywhere else the
			// engine or another mod may reach it, where it is not, and the game's own answer is
			// the right one.
			static RE::TESWorldSpace* WorldSpace(RE::TES* a_tes)
			{
				return cell ? cell->GetRuntimeData().worldSpace : worldSpaceOf(a_tes);
			}

			static inline void (*original)(void*, RE::TESObjectCELL*, bool) = nullptr;
			static inline REL::Relocation<RE::TESWorldSpace* (*)(RE::TES*)> worldSpaceOf;
			static inline thread_local RE::TESObjectCELL* cell = nullptr;
		};

		// The same mistake in the loader task that files large references once they are loaded: the
		// call for TES's worldspace is replaced by the cell's, which a register holds already.
		struct LargeRefTaskPatch
		{
			using Bytes = std::array<std::uint8_t, 7>;

			static std::uintptr_t Site()
			{
				static REL::Relocation<std::uintptr_t> site{ REL::RelocationID(17865, 18269), REL::Relocate(0x2C, 0x36) };
				return site.address();
			}

			static bool Check()
			{
				const auto version = REL::Module::get().version();
				const bool late = REL::Module::IsAE() && version >= REL::Version(1, 6, 629, 0);
				const Bytes cellWorld = !REL::Module::IsAE() ? Bytes{ 0x49, 0x8B, 0xAF, 0x20, 0x01, 0x00, 0x00 } :
				                        late                 ? Bytes{ 0x4C, 0x8B, 0xAE, 0x28, 0x01, 0x00, 0x00 } :
				                                               Bytes{ 0x4C, 0x8B, 0xAE, 0x20, 0x01, 0x00, 0x00 };
				const Bytes tesWorld = late ? Bytes{ 0x48, 0x8B, 0x88, 0x48, 0x01, 0x00, 0x00 } : Bytes{ 0x48, 0x8B, 0x88, 0x40, 0x01, 0x00, 0x00 };
				constexpr std::array<std::uint8_t, 3> tes{ 0x48, 0x8B, 0x05 };
				return Hooks::HasBytes(Site(), cellWorld, "large reference task (cell)") && Hooks::HasBytes(Site() + 7, tes, "large reference task (TES)") &&
				       Hooks::HasBytes(Site() + 14, tesWorld, "large reference task (worldspace)");
			}

			static void Install()
			{
				// mov rcx, rbp (SE) or mov rcx, r13; nop
				const Bytes patch = REL::Module::IsAE() ? Bytes{ 0x4C, 0x89, 0xE9, 0x0F, 0x1F, 0x40, 0x00 } : Bytes{ 0x48, 0x89, 0xE9, 0x0F, 0x1F, 0x40, 0x00 };
				REL::safe_write(Site() + 14, patch.data(), patch.size());
			}
		};

		// The engine's buffers of recent cells unload what falls off their end, which can be a cell we
		// hold attached: a crash the next frame.
		struct UnloadHook
		{
			static bool Keep(RE::TESObjectCELL* a_cell)
			{
				return a_cell && ((Detaching() && a_cell == PlayerCell()) || Street::Get().Holds(a_cell) || Room::Get().Holds(a_cell));
			}

			static std::uintptr_t Site()
			{
				static REL::Relocation<std::uintptr_t> site{ REL::RelocationID(13623, 13721) };
				return site.address();
			}

			// test rdx, rdx; jz to its ret: redone by the stub.
			static bool Check()
			{
				constexpr std::array<std::uint8_t, 5> entry{ 0x48, 0x85, 0xD2, 0x0F, 0x84 };
				if (!Hooks::HasBytes(Site(), entry, "unload of a buffered cell")) {
					return false;
				}
				const auto end = Site() + 9 + *reinterpret_cast<const std::int32_t*>(Site() + 5);
				constexpr std::array<std::uint8_t, 1> ret{ 0xC3 };
				return Hooks::HasBytes(end, ret, "unload of a buffered cell (end)");
			}

			static void Install()
			{
				std::array<std::uint8_t, 59> stub{
					0x51, 0x52, 0x41, 0x50, 0x41, 0x51,  // push rcx, rdx, r8, r9
					0x48, 0x83, 0xEC, 0x28,              // sub rsp, 28h
					0x48, 0x89, 0xD1,                    // mov rcx, rdx (the cell)
					0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0,  // mov rax, Keep
					0xFF, 0xD0,                          // call rax
					0x48, 0x83, 0xC4, 0x28,              // add rsp, 28h
					0x41, 0x59, 0x41, 0x58, 0x5A, 0x59,  // pop r9, r8, rdx, rcx
					0x84, 0xC0,                          // test al, al
					0x75, 0x13,                          // jnz ret
					0x48, 0x85, 0xD2,                    // test rdx, rdx
					0x74, 0x0E,                          // jz ret
					0xFF, 0x25, 0, 0, 0, 0,              // jmp [rip]
					0, 0, 0, 0, 0, 0, 0, 0,              //   site + 9
					0xC3                                 // ret
				};
				const auto keep = reinterpret_cast<std::uintptr_t>(&Keep);
				const auto resume = Site() + 9;
				std::memcpy(stub.data() + 15, &keep, sizeof(keep));
				std::memcpy(stub.data() + 50, &resume, sizeof(resume));
				auto& trampoline = SKSE::GetTrampoline();
				auto* copy = trampoline.allocate(stub.size());
				std::memcpy(copy, stub.data(), stub.size());
				trampoline.write_branch<5>(Site(), reinterpret_cast<std::uintptr_t>(copy));
			}
		};

		// A trip out of the interior (door, fast travel, script, coc) starts: the engine must get the
		// cells detached. Let go only on arrival, the frame never ended.
		void BeforeTrip(RE::PlayerCharacter* a_player)
		{
			const auto& queued = a_player->GetPlayerRuntimeData().queuedTargetLoc;
			if (!queued.isValid) {
				return;
			}
			// Within the same interior nothing else changes.
			if (queued.interior && queued.interior == a_player->GetParentCell() && !queued.world && !queued.fastTravelMarker) {
				Room::Get().Release("the player sets off");
				return;
			}
			// Everything of ours is wrapped up here, while the player still stands where the sounds
			// were heard. Left to the frame after the loading screen, the report measured distances
			// from the new space and printed that space's state as though it were this one's.
			Director::OnSetOff();
		}

		struct TeleportHook
		{
			static void Thunk(RE::PlayerCharacter* a_player)
			{
				BeforeTrip(a_player);
				func(a_player);
			}
			static inline REL::Relocation<decltype(Thunk)> func;
		};

		struct CenterOnCellHook
		{
			static void Thunk(RE::PlayerCharacter* a_player)
			{
				BeforeTrip(a_player);
				func(a_player);
			}
			static inline REL::Relocation<decltype(Thunk)> func;
		};

		// Main::Update once the frame's jobs are done: nothing else is in the physics here.
		struct EndOfFrameHook
		{
			static void Thunk()
			{
				func();
				Street::Get().StepAtEndOfFrame();
				Room::Get().StepAtEndOfFrame();
			}
			static inline REL::Relocation<decltype(Thunk)> func;
		};

		// Main::ResetGame: the world is torn down for the main menu, with no message to plugins.
		struct ResetGameHook
		{
			static constexpr std::array<std::uint8_t, 5> kEntry{ 0x48, 0x8B, 0xC4, 0x56, 0x57 };

			static void Thunk(RE::Main* a_main)
			{
				Director::OnResetGame("the game returns to the main menu");
				original(a_main);
			}
			static inline void (*original)(RE::Main*) = nullptr;
		};
	}

	Street& Street::Get()
	{
		static Street street;
		return street;
	}

	bool Street::InstallHooks()
	{
		const REL::Relocation<std::uintptr_t> graph{ REL::RelocationID(18518, 18976), REL::Relocate(0x135, 0x140) };
		const REL::Relocation<std::uintptr_t> largeRef{ REL::RelocationID(17811, 18223) };
		const REL::Relocation<std::uintptr_t> largeRefWorld{ REL::RelocationID(17811, 18223), REL::Relocate(0x32A, 0x339) };
		const REL::Relocation<std::uintptr_t> teleport{ REL::RelocationID(35565, 36564), REL::Relocate(0x53, 0x6E) };
		const REL::Relocation<std::uintptr_t> centerOnCell{ REL::RelocationID(39365, 40437), Hooks::Offset(0x26A, 0x26A, 0x26A, 0x270) };
		const REL::Relocation<std::uintptr_t> endOfFrame{ REL::RelocationID(35565, 36564), Hooks::Offset(0x5E8, 0xAA8, 0xAAD, 0xABF) };
		const REL::Relocation<std::uintptr_t> resetGame{ REL::RelocationID(35593, 36601) };

		// All of them looked at, so the log names every one that is wrong.
		bool ok = Hooks::IsCall(graph.address(), REL::RelocationID(99741, 106385), "room graph on attach");
		ok &= Hooks::HasBytes(largeRef.address(), LargeRefCellHook::kEntry, "large references on attach");
		ok &= Hooks::IsCall(largeRefWorld.address(), REL::RelocationID(13169, 13314), "worldspace of large references");
		ok &= LargeRefTaskPatch::Check();
		ok &= UnloadHook::Check();
		ok &= Hooks::IsCall(teleport.address(), REL::RelocationID(39366, 40438), "teleport");
		ok &= Hooks::IsCall(centerOnCell.address(), REL::RelocationID(39366, 40438), "teleport of coc");
		ok &= Hooks::IsCall(endOfFrame.address(), REL::RelocationID(34554, 35409), "end of frame");
		ok &= Hooks::HasBytes(resetGame.address(), ResetGameHook::kEntry, "return to the main menu");
		if (!ok) {
			return false;
		}

		Hooks::RedirectCall(AttachGraphHook::func, graph.address(), AttachGraphHook::Thunk);
		Hooks::AtEntry(LargeRefCellHook::original, largeRef.address(), LargeRefCellHook::kEntry, LargeRefCellHook::Thunk);
		// Through RedirectCall, so that the game's own answer is kept for the calls that aren't ours
		// and another mod's hook on the same site is chained to rather than cut off.
		Hooks::RedirectCall(LargeRefCellHook::worldSpaceOf, largeRefWorld.address(), LargeRefCellHook::WorldSpace);
		LargeRefTaskPatch::Install();
		UnloadHook::Install();
		Hooks::RedirectCall(TeleportHook::func, teleport.address(), TeleportHook::Thunk);
		Hooks::RedirectCall(CenterOnCellHook::func, centerOnCell.address(), CenterOnCellHook::Thunk);
		Hooks::RedirectCall(EndOfFrameHook::func, endOfFrame.address(), EndOfFrameHook::Thunk);
		Hooks::AtEntry(ResetGameHook::original, resetGame.address(), ResetGameHook::kEntry, ResetGameHook::Thunk);
		hooksInstalled = true;
		return true;
	}

	bool Street::Holds(const RE::TESObjectCELL* a_cell) const
	{
		return std::ranges::find(cells, a_cell) != cells.end();
	}

	void Street::Begin(RE::TESWorldSpace* a_world, std::int32_t a_x, std::int32_t a_y)
	{
		if (!hooksInstalled || Active() || !a_world) {
			return;
		}
		world = a_world;
		wanted.clear();
		wanted.emplace_back(static_cast<std::int16_t>(a_x), static_cast<std::int16_t>(a_y));
		for (int dy = -kRadius; dy <= kRadius; ++dy) {
			for (int dx = -kRadius; dx <= kRadius; ++dx) {
				if (dx || dy) {
					wanted.emplace_back(static_cast<std::int16_t>(a_x + dx), static_cast<std::int16_t>(a_y + dy));
				}
			}
		}
		next = 0;
		read.clear();
		phase = Phase::kReading;
	}

	bool Street::AttachOne(RE::TESObjectCELL* a_cell)
	{
		if (!Attachable(a_cell)) {
			return false;
		}
		everAttached = true;
		cells.push_back(a_cell);  // held from here on: the attach itself can push cells off a buffer
		adoptedLights += Cells::Attach(a_cell, scene.get());

		// Land is built only for the engine's own grid. Not GetLand(): it makes an empty one.
		auto* land = a_cell->GetRuntimeData().cellLand;
		using LandFlag = RE::OBJ_LAND::Flag;
		if (land && land->data.flags.any(LandFlag::kVertexNormals_HeightMap, LandFlag::kVertexColors, LandFlag::kLayers, LandFlag::kMPCD)) {
			landPending.push_back(a_cell);
		}
		return true;
	}

	void Street::FindPersistent()
	{
		persistentRefs.clear();
		persistentActors.clear();
		if (!world->persistentCell) {
			return;
		}
		std::unordered_set<std::uint64_t> shown;
		for (auto* cell : cells) {
			const auto* at = cell->GetCoordinates();
			shown.insert(CellKey(at->cellX, at->cellY));
		}
		// Every actor, wherever they stand now: a town's people walk into the street and out of it.
		world->persistentCell->ForEachReference([&](RE::TESObjectREFR* a_ref) {
			if (a_ref && a_ref->As<RE::Actor>()) {
				persistentActors.emplace_back(a_ref);
			} else if (a_ref && shown.contains(CellKeyAt(a_ref->GetPosition()))) {
				persistentRefs.emplace_back(a_ref);
			}
			return ForEach::kContinue;
		});
	}

	// Houses, paving and townspeople belong to the worldspace's persistent cell. Sorted by the cell
	// they stand in; those without 3D are queued with the engine's loader.
	void Street::QueuePersistent()
	{
		static REL::Relocation<void**>                                                         modelLoader{ REL::RelocationID(514183, 400332) };
		static REL::Relocation<void (*)(void*, RE::TESObjectREFR*, std::uint32_t, bool)>       queueReference{ REL::RelocationID(12910, 13057) };
		static REL::Relocation<std::uint32_t (*)(RE::TES*, RE::TESObjectCELL*, std::uint32_t)> loadPriority{ REL::RelocationID(13176, 13321) };

		persistentByCell.clear();
		std::unordered_map<std::uint64_t, const RE::TESObjectCELL*> byKey;
		for (auto* cell : cells) {
			const auto* at = cell->GetCoordinates();
			byKey.emplace(CellKey(at->cellX, at->cellY), cell);
		}
		for (const auto& actor : persistentActors) {
			if (actor->Get3D()) {
				if (const auto cell = byKey.find(CellKeyAt(actor->GetPosition())); cell != byKey.end()) {
					persistentByCell[cell->second].push_back(actor->GetFormID());
				}
			}
		}
		for (const auto& ref : persistentRefs) {
			const auto cell = byKey.find(CellKeyAt(ref->GetPosition()));
			if (cell == byKey.end()) {
				continue;
			}
			if (!ref->Get3D()) {
				auto* base = ref->GetBaseObject();
				auto* model = base ? base->As<RE::TESModel>() : nullptr;
				if (!model || !model->GetModel() || !model->GetModel()[0] || base->Is(RE::FormType::Door) || ref->IsDisabled() || ref->IsDeleted() ||
					static_cast<RE::TESObject*>(base)->IsMarker()) {
					continue;
				}
				// Once per street: the queue counts each in its cell, and the cell must have loaded data.
				auto* parent = ref->GetParentCell();
				if (parent && parent->GetRuntimeData().loadedData) {
					if (persistentQueued.insert(ref->GetFormID()).second) {
						queueReference(*modelLoader, ref.get(), loadPriority(RE::TES::GetSingleton(), parent, 0), false);
					}
					continue;
				}
				if (!persistentLoadTried.insert(ref->GetFormID()).second) {
					continue;
				}
				ref->Load3D(false);
				if (!ref->Get3D()) {
					continue;
				}
			}
			persistentByCell[cell->second].push_back(ref->GetFormID());
		}
	}

	void Street::AdoptPersistent(RE::TESObjectCELL* a_cell)
	{
		const auto refs = persistentByCell.find(a_cell);
		if (!Cell3D(a_cell) || refs == persistentByCell.end()) {
			return;
		}
		auto* root = scene.get();
		auto* havok = a_cell->GetbhkWorld();
		for (const auto id : refs->second) {
			auto* ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(id);
			auto* object = ref ? ref->Get3D() : nullptr;
			if (!object) {
				continue;
			}
			auto* actor = ref->As<RE::Actor>();
			if (actor && Settings::Get().reviveActors) {
				RaiseToHigh(actor);
			}
			// The 3D may hang in a node the engine took off the scene as a whole: that one is taken.
			RE::NiAVObject* top = object;
			while (top->parent) {
				top = top->parent;
			}
			if (top != root && top->AsNode() != RE::Main::WorldRootNode()) {
				root->AttachChild(top, true);
				borrowed.emplace_back(top);
			}
			// Their bodies went out of the Havok world as well; people fell through the paving.
			if (havok && !actor) {
				RE::BSVisit::TraverseScenegraphObjects(object, [&](RE::NiAVObject* a_object) {
					auto* collision = CollisionOf(a_object);
					auto* body = collision ? collision->body.get() : nullptr;
					if (body && !body->GetWorld1()) {
						body->MoveToWorld(havok);
					}
					return RE::BSVisit::BSVisitControl::kContinue;
				});
			}
		}
	}

	// Loose items are kept from being moved by their bodies: nothing in the street may fall or be
	// saved in another place because of us. Actors keep theirs.
	void Street::StillLooseObjects(RE::TESObjectCELL* a_cell)
	{
		a_cell->ForEachReference([&](RE::TESObjectREFR* a_ref) {
			auto* object = a_ref ? a_ref->Get3D() : nullptr;
			if (!object || a_ref->As<RE::Actor>()) {
				return ForEach::kContinue;
			}
			bool newly = false;
			RE::BSVisit::TraverseScenegraphObjects(object, [&](RE::NiAVObject* a_object) {
				auto* collision = CollisionOf(a_object);
				using Flag = RE::bhkNiCollisionObject::Flag;
				if (collision && collision->flags.any(Flag::kActive)) {
					auto*      rigid = RigidOf(collision);
					const auto before = static_cast<std::uint32_t>(collision->flags.underlying());
					stilled.push_back({ RE::NiPointer<RE::NiAVObject>(a_object), RE::NiPointer<RE::bhkNiCollisionObject>(collision), before, rigid && Asleep(rigid) });
					Pristine::FlagsChanged(collision, before);
					collision->flags.reset(Flag::kActive, Flag::kSyncOnUpdate);
					newly = true;
				}
				return RE::BSVisit::BSVisitControl::kContinue;
			});
			if (newly || object->world.translate.GetDistance(a_ref->GetPosition()) > 50.0f) {
				a_ref->Update3DPosition(true);
			}
			return ForEach::kContinue;
		});
	}

	void Street::RestoreStilled()
	{
		static REL::Relocation<void (*)(RE::hkpEntity*)> deactivate{ REL::RelocationID(60097, 60850) };
		const float                                      scale = RE::bhkWorld::GetWorldScale();
		std::vector<RE::TESObjectREFR*>                  moved;
		std::vector<RE::hkpRigidBody*>                   woken;
		// The world whose lock is taken below for them.
		auto* const                                      havok = cells.empty() ? nullptr : cells.front()->GetbhkWorld();
		const auto* const                                inWorld = havok ? havok->GetWorld1() : nullptr;
		for (auto& [object, collision, flags, asleep] : stilled) {
			*reinterpret_cast<std::uint32_t*>(&collision->flags) = flags;
			Pristine::FlagsBack(collision.get());
			auto* rigid = CollisionOf(object.get()) == collision.get() ? RigidOf(collision.get()) : nullptr;
			if (!rigid) {
				continue;
			}
			RE::hkVector4 at;
			collision->body->AsBhkRigidBody()->GetPosition(at);
			const RE::NiPoint3 bodyAt{ at.quad.m128_f32[0] / scale, at.quad.m128_f32[1] / scale, at.quad.m128_f32[2] / scale };
			// Further than a body's own offset from its node: the body has moved, the item hasn't.
			if (bodyAt.GetDistance(object->world.translate) > 100.0f) {
				auto* ref = RE::TESObjectREFR::FindReferenceFor3D(object.get());
				if (ref && std::ranges::find(moved, ref) == moved.end()) {
					moved.push_back(ref);
				}
			}
			// Only while the body is still in the world whose lock is taken below: by Release the
			// engine may have taken it out, and deactivating it elsewhere is not Havok's business.
			if (asleep && !Asleep(rigid) && inWorld && rigid->world == inWorld) {
				woken.push_back(rigid);
			}
		}
		for (auto* ref : moved) {
			ref->Update3DPosition(true);
		}
		if (havok && !woken.empty()) {
			RE::BSWriteLockGuard lock(havok->worldLock);
			for (auto* rigid : woken) {
				deactivate(rigid);
			}
		}
		stilled.clear();
	}

	bool Street::GroundUnderStreet() const
	{
		auto* havok = cells.front()->GetbhkWorld();
		if (!havok) {
			return false;
		}
		// Most of what could fall, not all: one guard on a wall walk would hold the street for good.
		int probed = 0, grounded = 0;
		for (auto* cell : cells) {
			cell->ForEachReference([&](RE::TESObjectREFR* a_ref) {
				auto*      base = a_ref ? a_ref->GetBaseObject() : nullptr;
				auto*      actor = a_ref ? a_ref->As<RE::Actor>() : nullptr;
				const bool falls = a_ref && a_ref->Get3D() && !a_ref->IsDisabled() && ((actor && !actor->IsDead()) || (base && base->IsInventoryObject()));
				if (falls) {
					++probed;
					grounded += GroundBelow(havok, a_ref->GetPosition(), 200.0f) ? 1 : 0;
				}
				return probed >= 12 ? ForEach::kStop : ForEach::kContinue;
			});
			if (probed >= 12) {
				break;
			}
		}
		// With nothing probed, 0 >= 0 held and Havok was let loose on a street no one had stood on.
		return probed > 0 && grounded * 4 >= probed * 3;
	}

	// The street ends where its nine cells do: whoever has no ground is held where they last had it.
	void Street::KeepOnGround()
	{
		auto* havok = cells.front()->GetbhkWorld();
		auto* lists = RE::ProcessLists::GetSingleton();
		if (!havok || !lists) {
			return;
		}
		std::unordered_map<RE::FormID, Footing> now;
		for (auto& handle : lists->highActorHandles) {
			const auto  actor = handle.get();
			auto* const cell = actor ? actor->GetParentCell() : nullptr;
			// Holds(cell), not just the same Havok world: an exterior cell the engine itself keeps
			// shares that world, and its people are none of our business to move.
			if (!cell || !Holds(cell) || cell->IsInteriorCell() || cell->GetbhkWorld() != havok || actor->IsPlayerRef() || !actor->Get3D() || !actor->GetCharController() || actor->IsDead() ||
				actor->IsInRagdollState() || actor->IsOnMount() || actor->AsActorState()->IsSwimming() || !actor->GetRace() ||
				actor->GetRace()->data.flags.any(RE::RACE_DATA::Flag::kFlies) || actor->AsActorState()->GetSitSleepState() != RE::SIT_SLEEP_STATE::kNormal) {
				continue;
			}
			const auto  id = actor->GetFormID();
			const auto  known = footings.find(id);
			auto        footing = known != footings.end() ? known->second : Footing{ actor->GetPosition() };
			const float depth = Settings::Get().footing;
			const auto  here = actor->GetPosition();
			// Where they are now first, always: held at a place of their own that never gets ground
			// again, they would be snapped back to it for good, walking on the spot. Their AI moves
			// them a little even while held, and that step is their way out.
			if (GroundBelow(havok, here, depth, actor.get())) {
				// Once per person, not once per let-go. Someone whose AI keeps walking off the edge
				// is held and let go again every other frame -- in one visit this wrote 14,601 lines,
				// 82% of the log, each one flushed to disk: Mila Valentia alone 6,005 times. The
				// going back and forth is still counted, and the count goes in the summary below.
				if (footing.held && ++letGoTimes[id] == 1) {
					logger::info("street: ground under {:08X} '{}' again at ({:.0f},{:.0f},{:.0f}), let go", id, actor->GetDisplayFullName(), here.x, here.y, here.z);
				}
				footing = { here, false };
			} else if (footing.held && GroundBelow(havok, footing.place, depth, actor.get())) {
				// The street caught up under the place they were held at.
				if (++letGoTimes[id] == 1) {
					logger::info("street: ground under {:08X} '{}' again at the place held, let go", id, actor->GetDisplayFullName());
				}
				footing = { footing.place, false };
			} else {
				if (!footing.held && ++heldTimes[id] == 1) {
					logger::info("street: no ground under {:08X} '{}', held at ({:.0f},{:.0f},{:.0f})", id, actor->GetDisplayFullName(), footing.place.x, footing.place.y, footing.place.z);
				}
				footing.held = true;
				actor->SetPosition(footing.place, true);
			}
			now.emplace(id, footing);
		}
		footings = std::move(now);
	}

	void Street::CheckReady(float a_delta)
	{
		int queued = 0;
		for (auto* cell : cells) {
			queued += Queued(cell);
		}
		stuckSeconds = queued > 0 && queued == lastQueued ? stuckSeconds + a_delta : 0.0f;
		lastQueued = queued;
		quietSeconds = queued == 0 || stuckSeconds > kStuckSeconds ? quietSeconds + a_delta : 0.0f;
		if (!ready && landPending.empty() && quietSeconds >= kQuietSeconds) {
			ready = true;
			logger::info("street: loaded ({} cell(s), {} borrowed persistent node(s), {} still item part(s), {} light(s) kept out of the interior, {} reference(s) stuck in the queue)",
				cells.size(), borrowed.size(), stilled.size(), adoptedLights, queued);
		}
	}

	void Street::Update(float a_delta)
	{
		if (phase == Phase::kIdle) {
			return;
		}
		const auto started = Clock::now();
		if (phase == Phase::kReading) {
			// A cell a frame: one that isn't in memory is read from the plugin files, 3-6 ms.
			while (next < wanted.size()) {
				const auto before = Clock::now();
				const auto [x, y] = wanted[next++];
				if (auto* cell = world->LoadCell(x, y)) {
					read.push_back(cell);
				}
				if (Ms(before) > 0.5f) {
					break;
				}
			}
			if (next == wanted.size()) {
				phase = Phase::kAttaching;
				next = 0;
			}
			return;
		}
		if (phase == Phase::kAttaching) {
			if (!scene) {
				scene = LightScene::Create();
			}
			if (next < read.size()) {
				auto*      cell = read[next++];
				const bool attached = AttachOne(cell);
				const auto* at = cell->GetCoordinates();
				logger::info("street: cell ({},{}) {} in {:.1f} ms", at ? at->cellX : 0, at ? at->cellY : 0, attached ? "attached" : "left to the engine", Ms(started));
				return;
			}
			read.clear();
			if (cells.empty()) {
				Release("no cell could be attached");
				return;
			}
			FindPersistent();
			phase = Phase::kLive;
			return;
		}

		// Taken over by the engine in a way we didn't see: nothing of it may be touched any more.
		if (!std::ranges::all_of(cells, [&](RE::TESObjectCELL* a_cell) {
				const auto* cell3D = Cell3D(a_cell);
				return a_cell->cellState.get() == CellState::kAttached && cell3D && cell3D->parent == scene.get();
			})) {
			Release("a street cell was taken over by the engine");
			return;
		}
		if (!landPending.empty()) {
			BuildLand(landPending.back());
			landPending.pop_back();
		}
		CheckReady(a_delta);

		// Everyone looked over in rounds, a cell a frame: all at once it was felt as judder.
		if (roundNext == 0 && (quietSeconds < 3.0f || (roundTimer -= a_delta) <= 0.0f)) {
			roundTimer = kRoundSeconds;
			roundNext = cells.size();
			QueuePersistent();
		}
		if (roundNext > 0) {
			auto* cell = cells[cells.size() - roundNext--];
			AdoptPersistent(cell);
			StillLooseObjects(cell);
		}
		if (Settings::Get().animateObjects) {
			std::ranges::for_each(cells, AnimateReferences);
		}
		adoptedLights += LightScene::Adopt(scene.get());

		auto* havok = cells.front()->GetbhkWorld();
		if (havok) {
			Recenter(havok, cells.front());
			if (Settings::Get().stepHavok && ready && !groundFound && (groundTimer -= a_delta) <= 0.0f) {
				groundTimer = 0.5f;
				groundFound = GroundUnderStreet();
				if (groundFound) {
					// The world's collision flag, without which its step does nothing. Set as the
					// engine's own attach sets it; an interior's detach clears it.
					static REL::Relocation<const std::uint8_t*> collisionOff{ REL::RelocationID(514184, 400334) };
					static_assert(offsetof(RE::bhkWorld, toggleCollision) == 0xC5F9);
					const bool was = std::exchange(havok->toggleCollision, *collisionOff == 0);
					logger::info("street: ground found under its people, physics on (world was {})", was ? "active" : "inactive");
				}
			}
			if (groundFound) {
				KeepOnGround();
				stepDue = true;  // only in frames the game itself runs: menus pause the street as well
			}
		}
		timing.Update(Ms(started));
	}

	void Street::StepAtEndOfFrame()
	{
		if (!std::exchange(stepDue, false) || phase != Phase::kLive || cells.empty()) {
			return;
		}
		auto* havok = cells.front()->GetbhkWorld();
		auto* here = PlayerCell();
		if (!havok || !here || here->GetbhkWorld() == havok) {
			return;
		}
		const auto started = Clock::now();
		Step(havok);
		timing.Step(Ms(started));
	}

	void Street::Release(std::string_view a_reason)
	{
		if (!Active()) {
			return;
		}
		// Before the trip: a sound of the real street outside would be moved into the room left.
		SoundTap::Pause();
		const auto started = Clock::now();
		// A cell read from the files and never attached crashed the AI later: those are attached
		// now, to be detached again below.
		for (auto* cell : read) {
			if (!Holds(cell) && cell->cellState.get() == CellState::kDataLoaded) {
				if (!scene) {
					scene = LightScene::Create();
				}
				AttachOne(cell);
			}
		}
		stepDue = false;
		landPending.clear();
		if (!stilled.empty()) {
			RestoreStilled();
		}

		// Persistent references' 3D goes back to how the engine left it, unparented. Remembered until
		// it hangs in a cell again: the engine hangs only the 3D that it loads itself.
		auto* root = scene.get();
		for (auto& object : borrowed) {
			if (object->parent == root) {
				root->DetachChild(object.get());
			}
			auto* ref = RE::TESObjectREFR::FindReferenceFor3D(object.get());
			if (ref && ref->Get3D() == object.get() && std::ranges::find(handed, ref->GetFormID()) == handed.end()) {
				handed.push_back(ref->GetFormID());
			}
		}
		borrowed.clear();

		auto* here = PlayerCell();
		int   detached = 0, forgotten = 0;
		for (auto* cell : cells | std::views::reverse) {
			RE::NiPointer<RE::NiAVObject> cell3D(Cell3D(cell));
			if (cell3D && cell3D->parent == root && cell != here) {
				// Off our root before the engine's detach, which would take another node's child.
				root->DetachChild(cell3D.get());
				Detach(cell);
				++detached;
			} else {
				++forgotten;
			}
		}
		cells.clear();
		read.clear();
		persistentRefs.clear();
		persistentActors.clear();
		persistentByCell.clear();
		persistentQueued.clear();
		persistentLoadTried.clear();
		footings.clear();
		LightScene::Retire(std::move(scene));
		scene = nullptr;
		int holds = 0, letGos = 0;
		for (const auto& [id, times] : heldTimes) {
			holds += times;
		}
		for (const auto& [id, times] : letGoTimes) {
			letGos += times;
		}
		logger::info("street: released ({}): {} cell(s) detached, {} left to the engine, {} person(s) held up {} time(s) for lack of ground and let go {} time(s), {:.1f} ms", a_reason,
			detached, forgotten, heldTimes.size(), holds, letGos, Ms(started));
		heldTimes.clear();
		letGoTimes.clear();

		phase = Phase::kIdle;
		world = nullptr;
		next = roundNext = 0;
		roundTimer = quietSeconds = stuckSeconds = groundTimer = 0.0f;
		lastQueued = adoptedLights = 0;
		ready = groundFound = false;
	}

	void Street::LetGoOfWorld(std::string_view a_reason)
	{
		Release(a_reason);
		handed.clear();
		if (!everAttached) {
			return;
		}
		everAttached = false;
		// Exterior cells left loaded and detached crash the next load (an actor's 3D hung into a cell
		// whose worldspace has no room graph any more). Those the engine holds itself it unloads too.
		auto*       tes = RE::TES::GetSingleton();
		auto*       grid = tes->gridCells;
		const auto* setting = RE::GetINISetting("uExterior Cell Buffer:General");
		if (!setting) {
			return;
		}
		const auto slots = setting->data.u;
		const auto heldByEngine = [&](const RE::TESObjectCELL* a_cell) {
			if (grid) {
				for (std::uint32_t i = 0; i < grid->length * grid->length; ++i) {
					if (grid->cells[i] == a_cell) {
						return true;
					}
				}
			}
			return tes->exteriorBuffer && std::find(tes->exteriorBuffer, tes->exteriorBuffer + slots, a_cell) != tes->exteriorBuffer + slots;
		};
		std::unordered_set<const RE::TESObjectCELL*> skyCells;
		for (auto* space : RE::TESDataHandler::GetSingleton()->GetFormArray<RE::TESWorldSpace>()) {
			if (space && space->skyCell) {
				skyCells.insert(space->skyCell);
			}
		}
		std::vector<RE::TESObjectCELL*> left;
		{
			const auto& [forms, lock] = RE::TESForm::GetAllForms();
			RE::BSReadLockGuard guard(lock);
			for (auto& [id, form] : *forms) {
				auto* cell = form ? form->As<RE::TESObjectCELL>() : nullptr;
				if (cell && !cell->IsInteriorCell() && cell->cellState.get() == CellState::kUnattached && !skyCells.contains(cell) && !heldByEngine(cell)) {
					left.push_back(cell);
				}
			}
		}
		static REL::Relocation<void (*)(RE::TES*, RE::TESObjectCELL*)> unloadCell{ REL::RelocationID(13623, 13721) };
		for (auto* cell : left) {
			unloadCell(tes, cell);
		}
		logger::info("street: {} detached exterior cell(s) unloaded before the world is replaced", left.size());
	}

	void Street::HangHandedPersistent()
	{
		if (handed.empty()) {
			return;
		}
		static REL::Relocation<void (*)(RE::TESObjectCELL*, RE::TESObjectREFR*, bool, bool)> attachRef3D{ REL::RelocationID(18683, 19165) };
		int hung = 0;
		std::erase_if(handed, [&](RE::FormID a_id) {
			auto* ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(a_id);
			auto* object = ref ? ref->Get3D() : nullptr;
			if (!object || object->parent) {
				return true;
			}
			auto* cell = ref->GetParentCell();
			if (!Cell3D(cell) || cell->cellState.get() != CellState::kAttached) {
				return false;
			}
			attachRef3D(cell, ref, true, false);
			++hung;
			return true;
		});
		if (hung) {
			logger::info("street: {} persistent reference(s) hung back into their cells, {} waiting", hung, handed.size());
		}
	}
}
