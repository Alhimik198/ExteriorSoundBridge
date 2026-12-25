#include "Director.h"

#include "Cells.h"
#include "Filter.h"
#include "Hooks.h"
#include "LightScene.h"
#include "Room.h"
#include "Settings.h"
#include "SoundTap.h"
#include "Speech.h"
#include "Street.h"
#include "Text.h"
#include "Weather.h"

namespace ESB::Director
{
	namespace
	{
		using ForEach = RE::BSContainer::ForEachResult;

		constexpr float kCellSize = 4096.0f;

		enum class Mode
		{
			kOff,
			kLoader,    // our own street
			kListening  // another mod keeps the street; nothing of the game's is touched
		};
		Mode mode = Mode::kOff;

		// The door to the space kept alive behind it: from a room the street, from the street a room.
		struct Way
		{
			RE::FormID         door = 0, linked = 0;
			RE::TESWorldSpace* world = nullptr;  // the street behind it
			std::int32_t       x = 0, y = 0;     // the street's cell
			RE::TESObjectCELL* room = nullptr;   // or the room
			DoorMapping        mapping;
			Footprint          there;
			bool               overlaps = false;  // the player's space shares numbers with it

			[[nodiscard]] bool Has(const RE::TESObjectCELL* a_cell) const { return a_cell && (room ? a_cell == room : !a_cell->IsInteriorCell()); }
		};

		RE::FormID         currentSpace = 0;  // the interior or the worldspace the player is in
		float              waited = 0.0f;
		bool               decided = false;
		std::optional<Way> way;
		bool               roomsWork = false;
		float              reportTimer = 0.0f, scanTimer = 0.0f;
		// A door that has been found nearer than ours, and for how many looks running. Switching at
		// the first look cost four whole attach and release rounds in sixteen seconds on Whiterun's
		// market, where the player only ran past the doors.
		constexpr int      kSwitchAfterLooks = 3;  // looks are half a second apart
		RE::FormID         nearerDoor = 0;
		int                nearerLooks = 0;

		// ---- animation events of the street's people --------------------------------------------

		// Footsteps and many voices of the body start as animation events. Counted apart from the
		// sounds, they tell "nobody moves" from "the engine drops the sound".
		class AnimationSink final : public RE::BSTEventSink<RE::BSAnimationGraphEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::BSAnimationGraphEvent* a_event, RE::BSTEventSource<RE::BSAnimationGraphEvent>*) override
			{
				if (a_event) {
					const std::string_view tag(a_event->tag.data() ? a_event->tag.data() : "");
					++all;
					if (tag.starts_with("Foot")) {
						++feet;
					} else if (tag.starts_with("SoundPlay")) {
						++sounds;
					}
				}
				return RE::BSEventNotifyControl::kContinue;
			}

			std::atomic<std::uint32_t> all = 0, feet = 0, sounds = 0;
		};
		AnimationSink animationSink;

		struct Watched
		{
			RE::ActorHandle handle;
			RE::NiPoint3    lastPlace;
			float           walked = 0.0f;
		};
		std::unordered_map<RE::FormID, Watched> watched;

		void StopWatching()
		{
			for (auto& [id, entry] : watched) {
				if (const auto actor = entry.handle.get(); actor && actor->Get3D()) {
					actor->RemoveAnimationGraphEventSink(&animationSink);
				}
			}
			watched.clear();
			animationSink.all = animationSink.feet = animationSink.sounds = 0;
		}

		struct Crowd
		{
			int with3D = 0, high = 0, moving = 0;
		};

		// Everyone of the street that has 3D, wherever they are kept.
		std::vector<RE::NiPointer<RE::Actor>> StreetActors()
		{
			std::vector<RE::NiPointer<RE::Actor>> actors;
			auto*                                 lists = RE::ProcessLists::GetSingleton();
			if (!lists || !way) {
				return actors;
			}
			const auto collect = [&](const RE::BSTArray<RE::ActorHandle>& a_handles) {
				for (const auto& handle : a_handles) {
					auto actor = handle.get();
					if (actor && !actor->IsPlayerRef() && actor->Get3D() && way->Has(actor->GetParentCell()) && way->there.Contains(actor->GetPosition())) {
						actors.push_back(std::move(actor));
					}
				}
			};
			collect(lists->highActorHandles);
			collect(lists->middleHighActorHandles);
			collect(lists->middleLowActorHandles);
			collect(lists->lowActorHandles);
			return actors;
		}

		void WatchStreet()
		{
			for (const auto& actor : StreetActors()) {
				auto [entry, added] = watched.try_emplace(actor->GetFormID(), Watched{ actor->GetHandle(), actor->GetPosition(), 0.0f });
				if (added) {
					actor->AddAnimationGraphEventSink(&animationSink);
				} else {
					entry->second.walked += actor->GetPosition().GetDistance(entry->second.lastPlace);
					entry->second.lastPlace = actor->GetPosition();
				}
			}
		}

		Crowd CountCrowd()
		{
			Crowd crowd;
			for (const auto& actor : StreetActors()) {
				++crowd.with3D;
				const auto* process = actor->GetActorRuntimeData().currentProcess;
				crowd.high += process && process->InHighProcess() ? 1 : 0;
			}
			for (auto& [id, entry] : watched) {
				crowd.moving += std::exchange(entry.walked, 0.0f) > 30.0f ? 1 : 0;
			}
			return crowd;
		}

		// ---- names ------------------------------------------------------------------------------

		// With po3's Tweaks editor IDs are kept for every form.
		std::string NameOf(const RE::TESForm* a_form)
		{
			if (!a_form) {
				return "-";
			}
			using EditorID = const char* (*)(std::uint32_t);
			static const auto tweaks = [] {
				const auto module = ::GetModuleHandleW(L"po3_Tweaks");
				return module ? reinterpret_cast<EditorID>(reinterpret_cast<void*>(::GetProcAddress(module, "GetFormEditorID"))) : nullptr;
			}();
			const char* name = tweaks ? tweaks(a_form->GetFormID()) : a_form->GetFormEditorID();
			return name && *name ? std::string(name) : std::format("{:08X}", a_form->GetFormID());
		}

		// The name and the id both, unless the name is the id already: without po3's Tweaks every
		// nameless form printed its id twice.
		std::string Titled(const RE::TESForm* a_form)
		{
			const auto name = NameOf(a_form);
			const auto id = a_form ? std::format("{:08X}", a_form->GetFormID()) : "-"s;
			return name == id ? id : name + " " + id;
		}


		const RE::BGSSoundDescriptorForm* DescriptorOf(std::uint64_t a_resource)
		{
			static const auto index = [] {
				std::unordered_map<std::uint64_t, const RE::BGSSoundDescriptorForm*> byFile;
				for (const auto* form : RE::TESDataHandler::GetSingleton()->GetFormArray<RE::BGSSoundDescriptorForm>()) {
					const auto* definition = form && form->soundDescriptor ? skyrim_cast<RE::BGSStandardSoundDef*>(form->soundDescriptor) : nullptr;
					if (!definition) {
						continue;
					}
					for (const auto& file : definition->soundFiles) {
						byFile.try_emplace((static_cast<std::uint64_t>(file.dir) << 32) | file.file, form);
					}
				}
				return byFile;
			}();
			const auto found = index.find(a_resource);
			return found != index.end() ? found->second : nullptr;
		}

		const RE::TESForm* CategoryForm(const RE::BSISoundCategory* a_category) noexcept
		{
			__try {
				return a_category ? skyrim_cast<const RE::BGSSoundCategory*>(a_category) : nullptr;
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return nullptr;
			}
		}

		float MaxDistance(const RE::BSISoundOutputModel* a_output) noexcept
		{
			__try {
				const auto* attenuation = a_output ? a_output->DoGetAttenuation() : nullptr;
				return attenuation ? attenuation->GetMaxDistance() : 0.0f;
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return 0.0f;
			}
		}

		// ---- report -----------------------------------------------------------------------------

		// Whose sound: the nearest actor by where their 3D stands. Told apart by it even where the
		// street's 3D is moved into the interior's coordinates (Open World's merge).
		RE::NiPointer<RE::Actor> OwnerOf(const RE::NiPoint3& a_place)
		{
			RE::NiPointer<RE::Actor> owner;
			float                    nearest = Settings::Get().ownerRadius;
			const auto               look = [&](RE::Actor* a_actor) {
				const auto* object = a_actor ? a_actor->Get3D() : nullptr;
				const float distance = object ? object->world.translate.GetDistance(a_place) : nearest;
				if (distance < nearest) {
					nearest = distance;
					owner.reset(a_actor);
				}
			};
			if (auto* lists = RE::ProcessLists::GetSingleton()) {
				for (const auto& handle : lists->highActorHandles) {
					look(handle.get().get());
				}
			}
			look(RE::PlayerCharacter::GetSingleton());
			return owner;
		}

		std::string Place(const RE::NiPoint3& a_point)
		{
			return std::format("({:.0f},{:.0f},{:.0f})", a_point.x, a_point.y, a_point.z);
		}

		constexpr std::size_t kSoundsShown = 24;
		std::mutex            statusLock;
		Status                status;

		void Show(std::string a_name, std::string a_owner, float a_distance, float a_limit)
		{
			std::scoped_lock guard(statusLock);
			status.sounds.insert(status.sounds.begin(), Status::Sound{ std::move(a_name), std::move(a_owner), a_distance, a_limit });
			if (status.sounds.size() > kSoundsShown) {
				status.sounds.pop_back();
			}
		}

		void ShowStreet()
		{
			const auto       weather = Weather::Describe();
			const auto       held = SoundTap::Muffled();
			const auto&      loaded = Street::Get();
			std::scoped_lock guard(statusLock);
			const auto& say = Text::Now();
			status.street = !way                     ? say.nothing :
			                way->room                ? NameOf(way->room) + (Room::Get().Live() ? say.alive : say.loading) :
			                mode == Mode::kListening ? say.streetKept :
			                loaded.Live()            ? say.streetAlive :
			                                           say.streetLoading;
			status.muffled = held;
			status.weather = weather;
		}

		struct SoundTally
		{
			int street = 0, interior = 0, streetByOwnerOnly = 0, remapped = 0, following = 0, filterable = 0, voices = 0, lines = 0;
			int beyond = 0;  // of the street's: made, but farther than its own attenuation reaches
		};
		SoundTally tally;

		void CollectSounds()
		{
			const auto& settings = Settings::Get();
			auto*       player = RE::PlayerCharacter::GetSingleton();
			for (const auto& sound : SoundTap::Take(300ms)) {
				const auto owner = OwnerOf(sound.last);
				const bool inStreet = way && !way->overlaps && way->there.Contains(sound.last);
				const auto* ownerCell = owner ? owner->GetParentCell() : nullptr;
				const bool ownerOutside = way && way->Has(ownerCell);
				const bool street = inStreet || ownerOutside;
				++(street ? tally.street : tally.interior);
				tally.streetByOwnerOnly += ownerOutside && !inStreet ? 1 : 0;
				tally.remapped += sound.remapped ? 1 : 0;
				tally.following += sound.positions > 2 ? 1 : 0;
				tally.voices += sound.voiceKnown ? 1 : 0;
				tally.filterable += sound.voiceKnown && (sound.voiceFlags & 0x8) != 0 ? 1 : 0;  // XAUDIO2_VOICE_USEFILTER
				const auto heardAt = sound.remapped ? way->mapping.ToHere(sound.last) : sound.last;
				const auto* descriptor = DescriptorOf(sound.resource);
				if (street) {
					const float limit = MaxDistance(sound.output);
					tally.beyond += limit > 0.0f && heardAt.GetDistance(player->GetPosition()) > limit ? 1 : 0;
					Show(descriptor ? NameOf(descriptor) : sound.category ? NameOf(CategoryForm(sound.category)) : std::string(Text::Now().aSpeech), owner ? std::string(owner->GetDisplayFullName()) : "-"s,
						heardAt.GetDistance(player->GetPosition()), MaxDistance(sound.output));
				}
				// Interior sounds only as a small sample, the street's are what is looked for.
				if (!settings.logSounds || tally.lines >= settings.maxSoundLines || (!street && tally.interior > 5)) {
					continue;
				}
				++tally.lines;
				// "the far side of the door", which in room mode is a room and not the street: the label
				// said STREET over an interior loop and read like a bug in the mapping.
				logger::info("  {} {} [{}] at {}{} | {:.0f} from the player, heard to {:.0f} | owner {} | positions {} moved {:.0f} | wall {} | {} ms | voice {}",
					street ? (way && way->room ? "ROOM    " : "STREET  ") : "interior",
					NameOf(descriptor), NameOf(CategoryForm(sound.category)), Place(sound.last), sound.remapped ? " -> " + Place(heardAt) : ""s,
					heardAt.GetDistance(player->GetPosition()), MaxDistance(sound.output),
					owner ? std::format("'{}' {:08X}{}", owner->GetDisplayFullName(), owner->GetFormID(), ownerOutside ? " outside" : "") : "-"s, sound.positions,
					sound.last.GetDistance(sound.first),
					sound.muffleHz > 0.0f ? std::format("{:.0f} Hz echo {:.2f} level {:.2f}", sound.muffleHz, sound.reverb, sound.level) : "-"s, sound.durationMs,
					sound.voiceKnown ? std::format("flags {:X} ch {} {} Hz", sound.voiceFlags, sound.voiceChannels, sound.voiceRate) : "unknown"s);
			}
		}

		void Report()
		{
			const auto crowd = CountCrowd();
			const bool room = way && way->room;
			const auto timing = room ? Room::Get().TakeTiming() : Street::Get().TakeTiming();
			const bool live = room ? Room::Get().Live() : Street::Get().Live();
			const bool active = room ? Room::Get().Active() : Street::Get().Active();
			const bool stepping = room ? Room::Get().Live() : Street::Get().Stepping();
			const auto done = std::exchange(tally, {});
			const auto early = SoundTap::TakeEarly();
			logger::info("REPORT {} {} | people with 3D {}, high process {}, walked {} | animation events {} (feet {}, SoundPlay {}) | street steps and hits {}/{}, earshot {}/{} | sounds: street {} (by owner only {}), "
						 "interior {}, without place {} | beyond their own reach {} | remapped {}, following {} | update {:.2f}/{:.2f} ms, physics {:.2f}/{:.2f} ms avg/max{}",
				room ? "room" : "street", mode == Mode::kListening ? "kept by another mod" : live ? "live" : active ? "loading" : "off", crowd.with3D, crowd.high, crowd.moving,
				animationSink.all.exchange(0), animationSink.feet.exchange(0), animationSink.sounds.exchange(0), early.made, early.impacts, early.heard, early.checks, done.street, done.streetByOwnerOnly, done.interior,
				SoundTap::TakePositionless(), done.beyond, done.remapped, done.following, timing.updates ? timing.updateSum / timing.updates : 0.0f, timing.updateMax,
				timing.steps ? timing.stepSum / timing.steps : 0.0f, timing.stepMax, mode == Mode::kLoader && !stepping ? " (physics off)" : "");
			const auto speech = Speech::Take();
			logger::info("  speech: lines {}, talks near the player {}/{} | {}", speech.lines, speech.inReach, speech.talks, Weather::Describe());
			// Whether the muffling reaches a voice at all: the curves are only a wish until XAudio2
			// is told. Answered in 0.5.1: the voice's own filter is never set -- it would want
			// XAUDIO2_VOICE_USEFILTER, which no voice carries -- while a way out is set some two
			// thousand times in ten seconds and never fails. So the direct path does arrive, by
			// the send's own filter. The old count of voices made with the filter flag is gone
			// with this: it measured the flag that turned out not to be the one in play.
			if (const auto filter = Filter::Take(); filter.watching) {
				logger::info("  filter: the voice's own set {} time(s) ({} failed), a way out {} time(s) ({} failed)", filter.direct, filter.directFailed, filter.send, filter.sendFailed);
			}

			std::scoped_lock guard(statusLock);
			status.with3D = crowd.with3D;
			status.high = crowd.high;
			status.moving = crowd.moving;
			status.stepsMade = early.made;
			status.steps = early.impacts;
			status.lines = speech.lines;
			status.talksNear = speech.inReach;
			status.talks = speech.talks;
			status.frameMs = (timing.updates ? timing.updateSum / timing.updates : 0.0f) + (timing.steps ? timing.stepSum / timing.steps : 0.0f);
		}

		// ---- the way out ------------------------------------------------------------------------

		// How the space behind a door lies on the player's side. The near door's data says where one
		// comes out on the far side, the far door's where one comes in on the near one, each looking
		// away from its door. Through the door is one way on both sides, so the space turns by the
		// difference.
		DoorMapping MappingOf(const RE::TESObjectREFR& a_near, const RE::DoorTeleportData& a_out, const RE::TESObjectREFR& a_far, const RE::DoorTeleportData& a_back)
		{
			const float turn = a_back.rotation.z + std::numbers::pi_v<float> - a_out.rotation.z;
			const auto  near_ = a_near.GetPosition(), far_ = a_far.GetPosition();
			return { { far_.x, far_.y, a_out.position.z }, { near_.x, near_.y, a_back.position.z }, std::sin(turn), std::cos(turn) };
		}

		std::optional<Way> FindExit(RE::TESObjectCELL* a_cell)
		{
			std::optional<Way> best;
			float               nearest = 0.0f;
			const auto          here = RE::PlayerCharacter::GetSingleton()->GetPosition();
			a_cell->ForEachReference([&](RE::TESObjectREFR* a_ref) {
				auto* base = a_ref ? a_ref->GetBaseObject() : nullptr;
				// IsMarker as in FindEntrance: a marker door has no sound behind it.
				if (!base || !base->Is(RE::FormType::Door) || a_ref->IsDisabled() || static_cast<RE::TESObject*>(base)->IsMarker()) {
					return ForEach::kContinue;
				}
				const auto* teleport = a_ref->extraList.GetByType<RE::ExtraTeleport>();
				const auto  linked = teleport && teleport->teleportData ? teleport->teleportData->linkedDoor.get() : nullptr;
				const auto* back = linked ? linked->extraList.GetByType<RE::ExtraTeleport>() : nullptr;
				auto*       world = linked ? linked->GetWorldspace() : nullptr;
				if (!world || !back || !back->teleportData) {
					return ForEach::kContinue;
				}
				const float distance = a_ref->GetPosition().GetDistance(here);
				if (best && distance >= nearest) {
					return ForEach::kContinue;
				}
				nearest = distance;
				Way exit;
				exit.door = a_ref->GetFormID();
				exit.linked = linked->GetFormID();
				exit.world = world;
				const auto outside = linked->GetPosition();
				exit.x = static_cast<std::int32_t>(std::floor(outside.x / kCellSize));
				exit.y = static_cast<std::int32_t>(std::floor(outside.y / kCellSize));
				exit.there = { (exit.x - 1) * kCellSize, (exit.y - 1) * kCellSize, (exit.x + 2) * kCellSize, (exit.y + 2) * kCellSize };
				exit.mapping = MappingOf(*a_ref, *teleport->teleportData, *linked, *back->teleportData);
				// The street as it lies round the interior's door mustn't reach into the street's own
				// numbers: a place there couldn't be told from one already moved.
				const float        half = 1.5f * kCellSize;
				const RE::NiPoint3 middle{ exit.there.minX + half, exit.there.minY + half, outside.z };
				const auto         moved = exit.mapping.ToHere(middle);
				const float        dx = moved.x - middle.x, dy = moved.y - middle.y;
				const float        sine = exit.mapping.sine, cosine = exit.mapping.cosine;
				// Two squares, one turned: apart if they are along a side of either.
				const float reach = half * (1.0f + std::abs(sine) + std::abs(cosine));
				const bool  apart = std::abs(dx) >= reach || std::abs(dy) >= reach || std::abs(dx * cosine - dy * sine) >= reach || std::abs(dx * sine + dy * cosine) >= reach;
				exit.overlaps = !apart || exit.there.Contains(here);
				best = exit;
				return ForEach::kContinue;
			});
			return best;
		}

		// The nearest door in the street that leads into an interior.
		std::optional<Way> FindEntrance(float a_within)
		{
			std::optional<Way> best;
			float              nearest = a_within;
			auto*              player = RE::PlayerCharacter::GetSingleton();
			auto*              tes = RE::TES::GetSingleton();
			const auto         here = player->GetPosition();
			const auto         look = [&](RE::TESObjectREFR* a_ref) {
				auto* base = a_ref ? a_ref->GetBaseObject() : nullptr;
				if (!base || !base->Is(RE::FormType::Door) || a_ref->IsDisabled() || static_cast<RE::TESObject*>(base)->IsMarker()) {
					return ForEach::kContinue;
				}
				const auto* out = a_ref->extraList.GetByType<RE::ExtraTeleport>();
				const auto  linked = out && out->teleportData ? out->teleportData->linkedDoor.get() : nullptr;
				const auto* back = linked ? linked->extraList.GetByType<RE::ExtraTeleport>() : nullptr;
				auto*       cell = linked ? linked->GetParentCell() : nullptr;
				const float distance = a_ref->GetPosition().GetDistance(here);
				if (!cell || !cell->IsInteriorCell() || !back || !back->teleportData || distance > nearest || Room::Get().Refused(cell)) {
					return ForEach::kContinue;
				}
				nearest = distance;
				Way found;
				found.door = a_ref->GetFormID();
				found.linked = linked->GetFormID();
				found.room = cell;
				found.mapping = MappingOf(*a_ref, *out->teleportData, *linked, *back->teleportData);
				const auto& middle = found.mapping.there;
				// How far a room is taken to reach from its door.
				const float half = Settings::Get().roomHalf;
				found.there = { middle.x - half, middle.y - half, middle.x + half, middle.y + half };
				// Apart from everything loaded round the player, or the street's own sounds would be moved.
				const float grid = tes->gridCells ? static_cast<float>(tes->gridCells->length / 2 + 1) * kCellSize : 3.0f * kCellSize;
				const float reach = std::max(grid, half * std::numbers::sqrt2_v<float> + a_within) + half;
				found.overlaps = std::abs(middle.x - here.x) < reach && std::abs(middle.y - here.y) < reach;
				best = found;
				return ForEach::kContinue;
			};
			tes->ForEachReferenceInRange(player, a_within, look);
			// Doors between spaces are persistent: a worldspace keeps those in a cell of their own,
			// which the walk above doesn't visit.
			const auto* world = player->GetWorldspace();
			if (world && world->persistentCell) {
				world->persistentCell->ForEachReferenceInRange(here, a_within, look);
			}
			return best;
		}

		// a_report: the last report of the space being left. Not when the world itself is going --
		// there is nothing left to report about, and a torn-down world is no place to walk.
		void Leave(std::string_view a_reason, bool a_report = true)
		{
			if (a_report && decided && way) {
				CollectSounds();
				Report();
			}
			SoundTap::Stop();
			Weather::Stop();
			StopWatching();
			Street::Get().Release(a_reason);
			Room::Get().Release(a_reason);
			way.reset();
			decided = false;
			waited = 0.0f;
			nearerDoor = 0;
			nearerLooks = 0;
			tally = {};
			ShowStreet();
			std::scoped_lock guard(statusLock);
			status.sounds.clear();
		}

		// Fire, water and the like by their category's name; the voice of a cow is among them too.
		std::unordered_set<const RE::BSISoundCategory*> AmbienceCategories()
		{
			std::unordered_set<const RE::BSISoundCategory*> found;
			std::string                                     names;
			for (const auto* form : RE::TESDataHandler::GetSingleton()->GetFormArray<RE::BGSSoundCategory>()) {
				const auto name = NameOf(form);
				if (form && (name.starts_with("AMB") || name.starts_with("AudioCategoryAMB") || name.starts_with("AudioCategoryWater"))) {
					found.insert(form);
					names += " " + name;
				}
			}
			logger::info("ambience: {} categories{}", found.size(), names);
			if (found.empty()) {
				// Without po3's Tweaks the engine keeps no editor ID for a sound category, so there
				// is nothing to match a name against and fire and water end up counted as work.
				logger::warn("ambience: no category was recognised, so the fire and water sliders will do nothing. Skyrim keeps no names for sound categories by itself: po3's Tweaks supplies them");
			}
			return found;
		}

		void Decide(RE::TESObjectCELL* a_cell)
		{
			decided = true;
			reportTimer = scanTimer = 0.0f;
			way = FindExit(a_cell);
			if (!way) {
				logger::info("interior {} has no door to the outside: nothing to listen to", NameOf(a_cell));
				return;
			}
			const bool remap = Settings::Get().remap && mode == Mode::kLoader && !way->overlaps;
			logger::info("interior {}: door {:08X} leads to {:08X} in {} cell ({},{}){}{}", NameOf(a_cell), way->door, way->linked, NameOf(way->world), way->x, way->y,
				way->overlaps ? ", interior and street coordinates overlap" : "", remap ? ", street sounds are moved to the door" : "");
			SoundTap::Start(way->overlaps ? std::nullopt : std::optional(way->there), way->mapping, remap, false);
			if (mode == Mode::kLoader) {
				Street::Get().Begin(way->world, way->x, way->y);
			}
		}

		// Outdoors: the room behind the nearest door, while the player is by it.
		void UpdateOutdoors(float a_delta, RE::TESWorldSpace* a_world)
		{
			const auto& settings = Settings::Get();
			const bool  look = (scanTimer -= a_delta) <= 0.0f;
			if (look) {
				scanTimer = 0.5f;
				Street::Get().HangHandedPersistent();
			}
			if (!settings.rooms || !roomsWork || !a_world) {
				return;
			}
			if (!way) {
				if ((waited += a_delta) < settings.enterDelay || !look) {
					return;
				}
				way = FindEntrance(settings.roomDistance);
				if (!way) {
					return;
				}
				decided = true;
				reportTimer = 0.0f;
				const bool remap = settings.remap && !way->overlaps;
				logger::info("street: door {:08X} leads into {}{}", way->door, Titled(way->room),
					way->overlaps ? ", its coordinates and the street's overlap: not loaded" : "");
				// Without the move nothing of the room could be heard: it isn't loaded for nothing.
				if (remap) {
					// Before the load: fires and other loops are given their place once, as they are made.
					SoundTap::Start(way->there, way->mapping, true, true);
					Room::Get().Begin(way->room, way->mapping.there);
				}
				return;
			}
			const auto* door = RE::TESForm::LookupByID<RE::TESObjectREFR>(way->door);
			const float distance = door ? door->GetPosition().GetDistance(RE::PlayerCharacter::GetSingleton()->GetPosition()) : std::numeric_limits<float>::max();
			if (distance > settings.roomDistance * 1.3f) {
				Leave("the player is away from the door");
				return;
			}
			if (look && distance > 300.0f) {
				const auto nearer = FindEntrance(std::min(distance * 0.6f, settings.roomDistance.load()));
				if (nearer && nearer->room != way->room) {
					// Looks are half a second apart, so this is a second and a half of standing by
					// the other door rather than running past it.
					nearerLooks = nearer->door == nearerDoor ? nearerLooks + 1 : 0;
					nearerDoor = nearer->door;
					if (nearerLooks >= kSwitchAfterLooks) {
						Leave("another door is nearer");
						waited = settings.enterDelay;
						return;
					}
				} else {
					nearerDoor = 0;
					nearerLooks = 0;
				}
			}
			if (way->overlaps || !settings.remap) {
				return;
			}
			Room::Get().Update(a_delta, std::clamp(1.0f - distance / (settings.roomDistance * 1.3f), 0.0f, 1.0f));
			if (!Room::Get().Active()) {
				Leave("the room is gone");
				return;
			}
			if (look) {
				WatchStreet();
				CollectSounds();
				ShowStreet();
			}
			if ((reportTimer += a_delta) >= settings.reportSeconds) {
				reportTimer = 0.0f;
				Report();
			}
		}

		void Update(float a_delta)
		{
			if (mode == Mode::kOff) {
				return;
			}
			SoundTap::UpdateTone();
			auto*       player = RE::PlayerCharacter::GetSingleton();
			auto*       cell = player->GetParentCell();
			auto*       ui = RE::UI::GetSingleton();
			if (!cell || !player->Get3D() || (ui && ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME))) {
				return;
			}
			Room::Get().DropStrayLights();
			auto*      world = cell->IsInteriorCell() ? nullptr : player->GetWorldspace();
			const auto space = world ? world->GetFormID() : cell->GetFormID();
			if (space != currentSpace) {
				if (decided) {
					Leave("the player is in another space");
				}
				currentSpace = space;
				waited = 0.0f;
			}
			if (!cell->IsInteriorCell()) {
				UpdateOutdoors(a_delta, world);
				return;
			}
			if (!decided) {
				if ((waited += a_delta) >= Settings::Get().enterDelay) {
					Decide(cell);
				}
				return;
			}
			if (!way) {
				return;
			}
			Street::Get().Update(a_delta);
			if (mode == Mode::kLoader) {
				Weather::Update(way->mapping.here, RE::TESForm::LookupByID<RE::TESObjectREFR>(way->linked));
			}
			if ((scanTimer -= a_delta) <= 0.0f) {
				scanTimer = 0.5f;
				WatchStreet();
				CollectSounds();
				ShowStreet();
			}
			if ((reportTimer += a_delta) >= Settings::Get().reportSeconds) {
				reportTimer = 0.0f;
				Report();
			}
		}

		struct PlayerUpdateHook
		{
			static void Thunk(RE::PlayerCharacter* a_player, float a_delta)
			{
				func(a_player, a_delta);
				Update(a_delta);
			}
			static inline REL::Relocation<decltype(Thunk)> func;
		};

		// Mods that attach the street themselves. Two loaders on the same cells can't work.
		const char* OtherLoader()
		{
			for (const auto* name : { "SeamlessSkyrim.dll", "Threshold.dll", "NoRoomLoading.dll", "No-Room-Loading.dll" }) {
				if (::GetModuleHandleA(name)) {
					return name;
				}
			}
			return nullptr;
		}
	}

	void Install()
	{
		if (!Settings::Get().enabled) {
			logger::info("disabled in the INI");
			return;
		}
		if (const char* other = OtherLoader()) {
			mode = Mode::kListening;
			logger::info("mode: listening only, {} keeps the street", other);
		} else if (!Settings::Get().loader) {
			mode = Mode::kListening;
			logger::info("mode: listening only, the loader is off in the INI");
		} else if (Street::Get().InstallHooks()) {
			mode = Mode::kLoader;
			logger::info("mode: own street loader");
			roomsWork = Room::Get().InstallHooks();
			if (!roomsWork) {
				logger::error("rooms aren't loaded from the street: not the expected code (see above)");
			}
		} else {
			mode = Mode::kListening;
			logger::error("mode: listening only, the loader's hook sites aren't what they should be (see above)");
		}
		{
			std::scoped_lock guard(statusLock);
			status.mode = mode == Mode::kLoader ? Text::Now().modeLoader : Text::Now().modeListening;
		}
		SoundTap::SetAmbience(AmbienceCategories());
		SoundTap::Install();
		if (mode == Mode::kLoader && Settings::Get().remap && !SoundTap::InstallEarly()) {
			logger::error("the engine's own check of earshot isn't what it should be: no footsteps from the street");
		}
		if (mode == Mode::kLoader && Settings::Get().remap && !Speech::Install()) {
			logger::error("the engine's speech isn't what it should be: only few lines from the street");
		}
		const REL::Relocation<std::uintptr_t> player{ RE::VTABLE_PlayerCharacter[0] };
		Hooks::RedirectVfunc(PlayerUpdateHook::func, player.address(), 0xAD, PlayerUpdateHook::Thunk);
	}

	Status GetStatus()
	{
		const auto&      say = Text::Now();
		std::scoped_lock guard(statusLock);
		auto             copy = status;
		if (copy.mode.empty()) {
			copy.mode = say.modeOff;
		}
		if (copy.street.empty()) {
			copy.street = say.nothing;
		}
		return copy;
	}

	void OnPreLoadGame()
	{
		Leave("a save is being loaded");
		Street::Get().LetGoOfWorld("a save is being loaded");
		currentSpace = 0;
	}

	// The world is torn down for the main menu, or a new game begins. Before this, the main menu
	// took only the street's world and the room: everything else of ours -- the door with its raw
	// pointers to a worldspace and a cell, the space the player was last in, the animation sinks,
	// the weather's handles, the sounds being followed -- was left as it was, and the next game
	// began on it.
	void OnSetOff()
	{
		Leave("the player sets off");
	}

	void OnResetGame(std::string_view a_reason)
	{
		Leave(a_reason, false);
		Street::Get().LetGoOfWorld(a_reason);
		LightScene::Forget();
		currentSpace = 0;
	}
}
