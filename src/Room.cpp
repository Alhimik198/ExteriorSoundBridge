#include "Room.h"

#include "Cells.h"
#include "Hooks.h"
#include "LightScene.h"
#include "Settings.h"
#include "SoundTap.h"
#include "Weather.h"

// Adapted from SeamlessSkyrim (src/Portal/Preload.cpp, RemoteCell.cpp), GPL-3.0-or-later.
// IDs in comments are AE's.
namespace ESB
{
	namespace
	{
		using CellState = RE::TESObjectCELL::CellState;
		using namespace Cells;

		constexpr float kQuietSeconds = 1.5f;   // load queues empty for so long: loaded
		constexpr float kStuckSeconds = 5.0f;   // queues that don't move for so long count as empty
		constexpr float kReadSeconds = 40.0f;   // not read by then: given up
		constexpr float kAskSeconds = 1.0f;     // a load the engine cancelled is asked for again
		constexpr int   kAsks = 3;
		constexpr float kRaiseSeconds = 1.0f;   // whoever came in meanwhile
		constexpr auto  kRefuseFor = 60s;

		// The engine's cell loader: its tasks by the cell's form ID, each from the request until it is
		// finished on the main thread or cancelled.
		struct CellLoader
		{
			mutable RE::BSReadWriteLock       lock;   // 00
			RE::BSTHashMap<RE::FormID, void*> tasks;  // 08
		};

		CellLoader* Loader()
		{
			static REL::Relocation<CellLoader**> loader{ REL::RelocationID(514741, 400899) };
			return *loader;
		}

		bool Pending(const RE::TESObjectCELL* a_cell)
		{
			const auto*               loader = Loader();
			const RE::BSReadLockGuard guard(loader->lock);
			return loader->tasks.contains(a_cell->GetFormID());
		}

		void AskFor(RE::TESObjectCELL* a_cell)
		{
			// As the engine's own preloading of the interiors behind doors (ID 13378), off by default.
			static REL::Relocation<void (*)(CellLoader*, RE::TESObjectCELL*, bool)> queue{ REL::RelocationID(18149, 18540) };
			queue(Loader(), a_cell, true);
		}

		// The engine's recent interiors, newest first, empty slots at the end.
		std::span<RE::TESObjectCELL*> Buffer()
		{
			static const auto* size = RE::GetINISetting("uInterior Cell Buffer:General");
			auto*              tes = RE::TES::GetSingleton();
			return size && tes && tes->interiorBuffer ? std::span(tes->interiorBuffer, size->data.u) : std::span<RE::TESObjectCELL*>();
		}

		bool InMemory(const RE::TESObjectCELL* a_cell)
		{
			const auto state = a_cell->cellState.get();
			return state != CellState::kUnloaded && state != CellState::kDataLoaded;
		}

		// RE::BSSpinLock has no try: the same two words. A holder is waited for up to a_seconds.
		bool TryLock(RE::BSSpinLock& a_lock, double a_seconds)
		{
			struct Words
			{
				volatile long owningThread;
				volatile long lockCount;
			};
			static_assert(sizeof(Words) == sizeof(RE::BSSpinLock));
			auto&      words = reinterpret_cast<Words&>(a_lock);
			const auto me = static_cast<long>(::GetCurrentThreadId());
			_mm_lfence();
			if (words.owningThread == me) {
				_InterlockedIncrement(&words.lockCount);
				return true;
			}
			const auto until = Clock::now() + std::chrono::duration<double>(a_seconds);
			for (int spins = 0; _InterlockedCompareExchange(&words.lockCount, 1, 0) != 0; ++spins) {
				// QueryPerformanceCounter costs more than the waiting does: asked every 64 pauses.
				if ((spins & 63) == 63 && Clock::now() >= until) {
					return false;
				}
				_mm_pause();
			}
			_mm_lfence();
			words.owningThread = me;
			_mm_sfence();
			return true;
		}

		// A fight's search looks for doors under the lock of their cell, its group's lock held; the
		// cell loader reads a room under the room's lock and asks about fights: each waited for the
		// other, and the game froze (the donor's, at Pinewatch). A search that can't have the cell's
		// lock at once goes without that cell's doors.
		struct SearchDoorsHook
		{
			static constexpr double kWaitSeconds = 0.002;

			static bool Thunk(void* a_finder, RE::TESForm* a_space, RE::NiPoint3* a_at, float a_radius, void* a_found)
			{
				auto* cell = a_space && a_space->GetFormType() == RE::FormType::WorldSpace ? static_cast<RE::TESWorldSpace*>(a_space)->persistentCell :
				             a_space                                                      ? a_space->As<RE::TESObjectCELL>() :
				                                                                            nullptr;
				if (!cell) {
					return func(a_finder, a_space, a_at, a_radius, a_found);
				}
				auto& lock = cell->GetRuntimeData().spinLock;
				if (!TryLock(lock, kWaitSeconds)) {
					return false;
				}
				const bool found = func(a_finder, a_space, a_at, a_radius, a_found);
				lock.Unlock();
				return found;
			}
			static inline REL::Relocation<decltype(Thunk)> func;
		};
	}

	Room& Room::Get()
	{
		static Room instance;
		return instance;
	}

	bool Room::InstallHooks()
	{
		const REL::Relocation<std::uintptr_t> search{ REL::RelocationID(43539, 44765), 0x5A };
		if (!Hooks::IsCall(search.address(), REL::RelocationID(29844, 30660), "a fight's search for doors")) {
			return false;
		}
		Hooks::RedirectCall(SearchDoorsHook::func, search.address(), SearchDoorsHook::Thunk);
		hooksInstalled = true;
		return true;
	}

	bool Room::Refused(const RE::TESObjectCELL* a_cell) const
	{
		const auto found = refused.find(a_cell->GetFormID());
		return found != refused.end() && Clock::now() - found->second < kRefuseFor;
	}

	void Room::Begin(RE::TESObjectCELL* a_cell, const RE::NiPoint3& a_door)
	{
		if (!hooksInstalled || Active() || !a_cell || !a_cell->IsInteriorCell() || a_cell == PlayerCell()) {
			return;
		}
		room = a_cell;
		door = a_door;
		phase = Phase::kReading;
	}

	void Room::Fail(std::string_view a_reason)
	{
		const auto now = Clock::now();
		std::erase_if(refused, [now](const auto& a_entry) { return now - a_entry.second >= kRefuseFor; });
		refused[room->GetFormID()] = now;
		Release(a_reason);
	}

	void Room::Update(float a_delta, float a_nearness)
	{
		if (phase == Phase::kIdle) {
			return;
		}
		seconds += a_delta;
		if (phase == Phase::kReading) {
			if (seconds > kReadSeconds) {
				Fail("not read in time");
				return;
			}
			if (Pending(room)) {
				return;
			}
			if (!InMemory(room)) {
				// Not asked for yet, or cancelled by a change of cells.
				if (seconds >= static_cast<float>(asked) * kAskSeconds) {
					if (asked == kAsks) {
						Fail("the engine doesn't read it");
						return;
					}
					++asked;
					everRead = true;
					AskFor(room);
				}
				return;
			}
			// The loader's task ends before the 3D of its references is in. Attached between, the
			// donor found an inn with a tenth of its objects.
			const int queued = room->GetRuntimeData().loadedData ? Queued(room) : 0;
			stuckSeconds = queued == lastQueued ? stuckSeconds + a_delta : 0.0f;
			lastQueued = queued;
			if (queued > 0 && stuckSeconds < kStuckSeconds) {
				return;
			}
			AttachNow();
			return;
		}

		const auto  started = Clock::now();
		const auto* cell3D = Cell3D(attached);
		if (attached->cellState.get() != CellState::kAttached || !cell3D || cell3D->parent != scene.get()) {
			Release("the room was taken over by the engine");
			return;
		}
		if (!ready) {
			const int queued = Queued(attached);
			stuckSeconds = queued > 0 && queued == lastQueued ? stuckSeconds + a_delta : 0.0f;
			lastQueued = queued;
			quietSeconds = queued == 0 || stuckSeconds > kStuckSeconds ? quietSeconds + a_delta : 0.0f;
			if (quietSeconds >= kQuietSeconds) {
				ready = true;
				logger::info("room: ready, {:.1f} s after it was asked for", seconds);
			}
		}
		const auto& settings = Settings::Get();
		if (settings.reviveActors && (raiseTimer -= a_delta) <= 0.0f) {
			raiseTimer = kRaiseSeconds;
			RaiseEveryone(attached);
		}
		if (settings.animateObjects) {
			AnimateReferences(attached);
		}
		LightScene::Adopt(scene.get());
		UpdateTone(a_nearness);
		stepDue = ready && settings.stepHavok;  // only in frames the game itself runs
		timing.Update(Ms(started));
	}

	void Room::AttachNow()
	{
		const auto state = room->cellState.get();
		if (room == PlayerCell() || state == CellState::kAttached || state == CellState::kAttaching || state == CellState::kDetaching) {
			Fail("the engine has it attached itself");
			return;
		}
		const auto started = Clock::now();
		LightScene::Drop(Cell3D(room));
		scene = LightScene::Create();
		attached = room;  // held from here on: the attach itself can push cells off a buffer
		const int lights = Cells::Attach(room, scene.get());
		phase = Phase::kLive;
		lastQueued = 0;
		stuckSeconds = quietSeconds = 0.0f;
		logger::info("room: attached {:.1f} s after it was asked for, in {:.1f} ms, {} light(s) kept out of the street", seconds, Ms(started), lights);
	}

	void Room::UpdateTone(float a_nearness)
	{
		if (!toneTried) {
			toneTried = true;
			const auto* extra = attached->extraList.GetByType<RE::ExtraCellAcousticSpace>();
			auto*       sound = extra && extra->space ? extra->space->loopingSound : nullptr;
			if (!sound) {
				logger::info("room: no loop of its own");
			} else if (Weather::BuildUnjudged(tone, sound)) {
				logger::info("room: its own loop is {:08X}", sound->GetFormID());
				// In the room's coordinates: moved to the street's door and muffled as all the rest.
				tone.SetPosition(door);
				tone.SetVolume(0.0f);
				tone.Play();
			} else {
				logger::warn("room: the engine built no sound for its loop {:08X}", sound->GetFormID());
			}
		}
		if (tone.IsValid() && std::abs(toneVolume - a_nearness) >= 0.02f) {
			toneVolume = a_nearness;
			tone.SetVolume(a_nearness);
		}
	}

	void Room::StopTone()
	{
		if (tone.IsValid()) {
			tone.FadeOutAndRelease(300);
		}
		tone = {};
		toneTried = false;
		toneVolume = -1.0f;
	}

	void Room::StepAtEndOfFrame()
	{
		if (!std::exchange(stepDue, false) || phase != Phase::kLive || !attached) {
			return;
		}
		auto* havok = attached->GetbhkWorld();
		auto* here = PlayerCell();
		if (!havok || !here || here->GetbhkWorld() == havok) {
			return;
		}
		const auto started = Clock::now();
		Step(havok);
		timing.Step(Ms(started));
	}

	void Room::Release(std::string_view a_reason)
	{
		if (!Active()) {
			return;
		}
		// Before the trip: a sound of the real room would be moved into the street left.
		SoundTap::Pause();
		StopTone();
		const auto started = Clock::now();
		stepDue = false;
		if (attached) {
			auto*                         root = scene.get();
			RE::NiPointer<RE::NiAVObject> cell3D(Cell3D(attached));
			if (cell3D && cell3D->parent == root && attached != PlayerCell()) {
				// Off our root before the engine's detach, which would take another node's child.
				root->DetachChild(cell3D.get());
				Detach(attached);
			}
			LightScene::Retire(std::move(scene));
			scene = nullptr;
		}
		logger::info("room: released ({}), {:.1f} ms", a_reason, Ms(started));
		attached = room = nullptr;
		phase = Phase::kIdle;
		seconds = stuckSeconds = quietSeconds = raiseTimer = 0.0f;
		lastQueued = asked = 0;
		ready = false;
	}

	void Room::DropStrayLights()
	{
		if (!everRead) {
			return;
		}
		for (auto* cell : Buffer()) {
			if (const auto state = cell ? cell->cellState.get() : CellState::kAttached;
				cell && cell != attached && cell != PlayerCell() && state != CellState::kAttached && state != CellState::kAttaching) {
				if (auto* cell3D = Cell3D(cell)) {
					LightScene::Drop(cell3D);
				}
			}
		}
	}
}
