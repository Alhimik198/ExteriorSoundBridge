#include "SoundTap.h"

#include "Filter.h"

#include "Hooks.h"
#include "Settings.h"

namespace ESB
{
	RE::NiPoint3 DoorMapping::ToHere(const RE::NiPoint3& a_point) const
	{
		const float x = a_point.x - there.x, y = a_point.y - there.y;
		return { here.x + x * cosine + y * sine, here.y - x * sine + y * cosine, here.z + a_point.z - there.z };
	}

	RE::NiPoint3 DoorMapping::ToThere(const RE::NiPoint3& a_point) const
	{
		const float x = a_point.x - here.x, y = a_point.y - here.y;
		return { there.x + x * cosine - y * sine, there.y + x * sine + y * cosine, there.z + a_point.z - here.z };
	}

	bool Footprint::Contains(const RE::NiPoint3& a_point) const
	{
		return a_point.x >= minX && a_point.x < maxX && a_point.y >= minY && a_point.y < maxY;
	}
}

namespace ESB::SoundTap
{
	namespace
	{
		using Clock = std::chrono::steady_clock;

		constexpr std::uint32_t kTypeMusic = 1u << 5;
		constexpr std::size_t   kMaxTracked = 512;

		std::atomic<bool>                           enabled = false;
		std::shared_mutex                           mapLock;  // the hooks come from several threads
		std::optional<Footprint>                    there;
		DoorMapping                                 mapping;
		bool                                        remap = false;
		std::atomic<bool>                           room = false;  // there is a room, here the street
		// The player's place, kept up to date by the main thread: the gates below are asked from
		// several threads and must not look the player up themselves. One value, not three: read
		// apart, a teleport could hand out (new x, old y, old z) -- a place that never existed.
		struct Listener
		{
			float x = 0.0f, y = 0.0f, z = 0.0f;
		};
		std::atomic<Listener>                       listener;
		std::mutex                                  lock;
		std::unordered_map<std::uintptr_t, Playing> tracked;
		std::atomic<std::uint32_t>                  positionless = 0;

		// Fields of BSGameSound and BSXAudio2GameSound by offset, the same in SE and AE (verified
		// in X-ray and Krypton). They are reached this way because their types would pull half the
		// audio engine in with them -- but the donor does name every one of them, so the build
		// stops here if CommonLibSSE ever moves one, rather than handing the engine a pointer into
		// the middle of something else.
		constexpr std::size_t kResource = 0x40;
		constexpr std::size_t kType = 0x50;
		constexpr std::size_t kDuration = 0x60;
		constexpr std::size_t kVolume = 0x70;
		constexpr std::size_t kCategory = 0xB0;
		constexpr std::size_t kOutputModel = 0xB8;
		constexpr std::size_t kSourceVoice = 0x128;
		constexpr std::size_t kVolumeCurve = 0x1B8;        // X3DAUDIO_EMITTER::pVolumeCurve
		constexpr std::size_t kDirectFilterCurve = 0x1C8;  // X3DAUDIO_EMITTER::pLPFDirectCurve
		constexpr std::size_t kReverbFilterCurve = 0x1D0;  // X3DAUDIO_EMITTER::pLPFReverbCurve
		constexpr std::size_t kReverbCurve = 0x1D8;        // X3DAUDIO_EMITTER::pReverbCurve
		constexpr float       kFallbackRate = 48000.0f;    // only until the voice says its own

		static_assert(offsetof(RE::BSGameSound, resourceID) == kResource);
		static_assert(offsetof(RE::BSGameSound, soundType) == kType);
		static_assert(offsetof(RE::BSGameSound, durationMilliseconds) == kDuration);
		static_assert(offsetof(RE::BSGameSound, volume) == kVolume);
		static_assert(offsetof(RE::BSGameSound, category) == kCategory);
		static_assert(offsetof(RE::BSGameSound, outputModel) == kOutputModel);
		static_assert(offsetof(RE::BSXAudio2GameSound, sourceVoice) == kSourceVoice);
		static_assert(offsetof(RE::BSXAudio2GameSound, emitter) + offsetof(RE::X3DAUDIO_EMITTER, pVolumeCurve) == kVolumeCurve);
		static_assert(offsetof(RE::BSXAudio2GameSound, emitter) + offsetof(RE::X3DAUDIO_EMITTER, pLPFDirectCurve) == kDirectFilterCurve);
		static_assert(offsetof(RE::BSXAudio2GameSound, emitter) + offsetof(RE::X3DAUDIO_EMITTER, pLPFReverbCurve) == kReverbFilterCurve);
		static_assert(offsetof(RE::BSXAudio2GameSound, emitter) + offsetof(RE::X3DAUDIO_EMITTER, pReverbCurve) == kReverbCurve);

		// Guarded: plain data only in here.
		bool Read(const RE::BSGameSound* a_sound, Playing& a_out) noexcept
		{
			__try {
				const auto*         raw = reinterpret_cast<const std::byte*>(a_sound);
				RE::BSResource::ID  id;
				std::memcpy(&id, raw + kResource, sizeof(id));
				a_out.resource = (static_cast<std::uint64_t>(id.dir) << 32) | id.file;
				std::memcpy(&a_out.type, raw + kType, sizeof(a_out.type));
				std::memcpy(&a_out.durationMs, raw + kDuration, sizeof(a_out.durationMs));
				std::memcpy(&a_out.category, raw + kCategory, sizeof(a_out.category));
				std::memcpy(&a_out.output, raw + kOutputModel, sizeof(a_out.output));
				return true;
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return false;
			}
		}

		struct VoiceDetails  // XAUDIO2_VOICE_DETAILS of XAudio2 2.7
		{
			std::uint32_t creationFlags, inputChannels, inputSampleRate;
		};

		void* VoiceOf(const RE::BSGameSound* a_sound) noexcept
		{
			__try {
				return *reinterpret_cast<void* const*>(reinterpret_cast<const std::byte*>(a_sound) + kSourceVoice);
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return nullptr;
			}
		}

		bool ReadVoice(const RE::BSGameSound* a_sound, VoiceDetails& a_out) noexcept
		{
			__try {
				void* voice = VoiceOf(a_sound);
				if (!voice) {
					return false;
				}
				// IXAudio2Voice vtable 0: GetVoiceDetails.
				using GetVoiceDetails = void(__stdcall*)(void*, VoiceDetails*);
				reinterpret_cast<GetVoiceDetails>((*reinterpret_cast<const std::uintptr_t* const*>(voice))[0])(voice, &a_out);
				return true;
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return false;
			}
		}

		// How far the sound carries by its own output model: the same reach the report prints as
		// "heard to". Guarded, like everything else reached through the engine's own objects.
		float ReachOf(const RE::BSGameSound* a_sound) noexcept
		{
			__try {
				const auto* output = *reinterpret_cast<const RE::BSISoundOutputModel* const*>(reinterpret_cast<const std::byte*>(a_sound) + kOutputModel);
				const auto* attenuation = output ? output->DoGetAttenuation() : nullptr;
				const float reach = attenuation ? attenuation->GetMaxDistance() : 0.0f;
				return std::isfinite(reach) && reach > 0.0f ? reach : 0.0f;
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return 0.0f;
			}
		}

		bool Valid(const RE::NiPoint3& a_point)
		{
			return std::isfinite(a_point.x) && std::isfinite(a_point.y) && std::isfinite(a_point.z) && std::abs(a_point.x) + std::abs(a_point.y) + std::abs(a_point.z) > 1.0f;
		}

		// The near door, in the player's own space. Under mapLock, as the mapping always is, so it
		// is taken once where the lock is already held and carried with the sound from there.
		std::optional<RE::NiPoint3> Doorway()
		{
			std::shared_lock guard(mapLock);
			return remap && there ? std::optional{ mapping.here } : std::nullopt;
		}

		// Where a street sound is heard from, if a_position is the street's.
		bool Remap(const RE::NiPoint3& a_position, RE::NiPoint3& a_out)
		{
			if (!enabled.load(std::memory_order_relaxed)) {
				return false;
			}
			std::shared_lock guard(mapLock);
			if (!remap || !there || !there->Contains(a_position)) {
				return false;
			}
			a_out = mapping.ToHere(a_position);
			return true;
		}

		// For the engine's own yes/no gates. The same place, but with the door laid onto the player,
		// so that only the way from the door to the source is counted: inside the house there is a
		// wall where the gates see empty air, and the way across the room is added to the distance.
		// A gate asks about distance alone; where the sound is finally made stays the true place.
		bool RemapForGate(const RE::NiPoint3& a_position, RE::NiPoint3& a_out)
		{
			if (!enabled.load(std::memory_order_relaxed)) {
				return false;
			}
			std::shared_lock guard(mapLock);
			if (!remap || !there || !there->Contains(a_position)) {
				return false;
			}
			const auto place = mapping.ToHere(a_position);
			const auto at = listener.load(std::memory_order_relaxed);
			a_out = { place.x - mapping.here.x + at.x, place.y - mapping.here.y + at.y, place.z - mapping.here.z + at.z };
			return true;
		}

		// Where the last steps and hits were moved to, and from. Their sound gets the moved place, and
		// maybe on another thread: this tells that it is the street's.
		struct MovedImpact
		{
			RE::NiPoint3      from, to;
			Clock::time_point when;
		};
		std::mutex                  movedLock;
		std::array<MovedImpact, 64> movedImpacts;
		std::size_t                 movedNext = 0;

		void NoteMoved(const RE::NiPoint3& a_from, const RE::NiPoint3& a_to)
		{
			std::scoped_lock guard(movedLock);
			movedImpacts[movedNext++ % movedImpacts.size()] = { a_from, a_to, Clock::now() };
		}

		// Newest first. Two rooms in a row can put an impact at the same gate place inside the one
		// second these are kept -- in the log the two were 497 ms apart -- and the older entry won,
		// sending the sound to a place the new room knows nothing of.
		std::optional<RE::NiPoint3> MovedFrom(const RE::NiPoint3& a_place)
		{
			const auto       now = Clock::now();
			std::scoped_lock guard(movedLock);
			for (std::size_t i = 0; i < movedImpacts.size(); ++i) {
				const auto& moved = movedImpacts[(movedNext + movedImpacts.size() - 1 - i) % movedImpacts.size()];
				if (now - moved.when < 1s && moved.to.GetSquaredDistance(a_place) < 1.0f) {
					return moved.from;
				}
			}
			return std::nullopt;
		}

		void ForgetMoved()
		{
			std::scoped_lock guard(movedLock);
			movedImpacts = {};
			movedNext = 0;
		}

		std::atomic<std::uint32_t> impacts = 0, made = 0, checks = 0, heard = 0;

		// BGSImpactManager::PlayImpactDataSounds: footsteps and hits. Their place decides about
		// earshot, about the room left in the pool of steps and about where the sound is made.
		struct ImpactHook
		{
			using Data = RE::BGSImpactManager::ImpactSoundData;

			static bool Thunk(RE::BGSImpactManager* a_manager, Data& a_data)
			{
				RE::NiPoint3 place;
				if (!a_data.position || !RemapForGate(*a_data.position, place)) {
					return original(a_manager, a_data);
				}
				++impacts;
				NoteMoved(*a_data.position, place);
				auto* const before = std::exchange(a_data.position, &place);
				const bool  result = original(a_manager, a_data);
				a_data.position = before;
				made += result ? 1 : 0;
				return result;
			}
			static inline bool (*original)(RE::BGSImpactManager*, Data&) = nullptr;
		};

		// Whether a sound at a place is in earshot of the listener (AE ID 33048).
		struct EarshotHook
		{
			static bool Thunk(RE::BGSSoundDescriptorForm* a_sound, const RE::NiPoint3* a_position)
			{
				RE::NiPoint3 place;
				if (!a_position || !RemapForGate(*a_position, place)) {
					return original(a_sound, a_position);
				}
				++checks;
				const bool result = original(a_sound, &place);
				heard += result ? 1 : 0;
				return result;
			}
			static inline bool (*original)(RE::BGSSoundDescriptorForm*, const RE::NiPoint3*) = nullptr;
		};

		// ---- how a street sound is heard through the wall ---------------------------------------

		// Two floats, so eight bytes either way; kept out of the pack below so that it is aligned
		// as a float wants. The audio thread reads these while the main thread writes them, and a
		// float that straddles a cache line can be read half written.
		struct CurvePoint
		{
			float distance, value;
		};
		static_assert(sizeof(CurvePoint) == 8 && alignof(CurvePoint) == 4);

#pragma pack(push, 1)  // as x3daudio.h: a pointer and a count, with no padding after
		struct Curve
		{
			CurvePoint*   points;
			std::uint32_t count;
		};
#pragma pack(pop)
		static_assert(sizeof(Curve) == 12);

		// A curve of its own for every sound of the space behind the door. Each is two points of the
		// same value, so X3DAudio hands the same number over at any distance of its own reckoning;
		// how the muffling falls with distance is our own doing, in UpdateTone, where the distance is
		// measured in the game's own units. The engine sets the filter of the sound's way to the main
		// mix from the first curve (cutoff = value x rate / 6) and its part in the room's
		// reverberation from the second, each time it places the sound. Null, as it leaves them, are
		// X3DAudio's own.
		struct Muffle
		{
			// First, so that nothing before them can push a float off its alignment.
			CurvePoint    loud[2]{ { 0.0f, 1.0f }, { 1.0f, 1.0f } };
			CurvePoint    direct[2]{ { 0.0f, 1.0f }, { 1.0f, 1.0f } };
			CurvePoint    reverb[2]{ { 0.0f, 1.0f }, { 1.0f, 1.0f } };
			CurvePoint    tail[2]{ { 0.0f, 1.0f }, { 1.0f, 1.0f } };
			Curve         loudCurve{ loud, 2 };
			Curve         directCurve{ direct, 2 };
			Curve         reverbCurve{ reverb, 2 };
			Curve         tailCurve{ tail, 2 };
			// What the engine had there before us. Null is X3DAudio's own default, which for volume
			// is the inverse square law -- not the same thing as "nothing", so it is put back.
			Curve*        wasLoud = nullptr;
			Curve*        wasDirect = nullptr;
			Curve*        wasReverb = nullptr;
			Curve*        wasTail = nullptr;
			std::uint32_t rate = 0;   // of the voice: the cutoff is reckoned against it, not the mix
			float         reach = 0.0f;  // how far the sound carries by its own model
			RE::NiPoint3  heard;      // where it is heard, in the player's own space
			RE::NiPoint3  doorway;    // the door it is heard through, in the same space
			bool          throughDoor = false;
			bool          impact = false;
			bool          placed = false;
		};
		// What matters is that every point the audio thread reads sits where a float belongs: the
		// pack below is for Curve alone, and a bool put before these once pushed them to offset 5.
		static_assert(offsetof(Muffle, loud) % alignof(float) == 0);
		static_assert(offsetof(Muffle, direct) % alignof(float) == 0);
		static_assert(offsetof(Muffle, reverb) % alignof(float) == 0);
		static_assert(offsetof(Muffle, tail) % alignof(float) == 0);

		template <class T>
		T& Field(RE::BSGameSound* a_sound, std::size_t a_offset)
		{
			return *reinterpret_cast<T*>(reinterpret_cast<std::byte*>(a_sound) + a_offset);
		}

		// The sounds of the space behind the door that live. Out of here before the object goes
		// (DestroyHook). The curves are handed to the engine by address, so they are held apart:
		// a rehash of the map must not move them.
		std::shared_mutex                                              muffledLock;
		std::unordered_map<RE::BSGameSound*, std::unique_ptr<Muffle>>   muffled;
		// Pause comes from the main thread, while the audio thread may be inside X3DAudioCalculate
		// with the address of a curve already in a register. So the main thread lets go of nothing
		// at once: it nulls the pointers and puts the curves here, to be freed a while later.
		struct Shelved
		{
			std::unique_ptr<Muffle> state;
			Clock::time_point       when;
		};
		std::vector<Shelved>                                           shelved;  // under muffledLock
		std::unordered_set<const RE::BSISoundCategory*>                ambience;

		// What the wall is letting through for one sound: the cutoff in Hz and its part in the
		// room's reverberation, as the curves were last set.
		struct Heard
		{
			float cutoff = 0.0f;
			float echo = 0.0f;
			float level = 0.0f;  // what the distance is allowed to leave of it
		};

		// Under muffledLock, defined below KindOf.
		Heard Tune(RE::BSGameSound* a_sound, Muffle& a_state);

		Heard Hold(RE::BSGameSound* a_sound, bool a_impact, const RE::NiPoint3& a_heard, const std::optional<RE::NiPoint3>& a_doorway)
		{
			std::unique_lock guard(muffledLock);
			auto&            state = muffled[a_sound];
			if (!state) {
				state = std::make_unique<Muffle>();
				state->impact = a_impact;
				state->reach = ReachOf(a_sound);
				state->wasLoud = Field<Curve*>(a_sound, kVolumeCurve);
				state->wasDirect = Field<Curve*>(a_sound, kDirectFilterCurve);
				state->wasReverb = Field<Curve*>(a_sound, kReverbCurve);
				state->wasTail = Field<Curve*>(a_sound, kReverbFilterCurve);
				Field<Curve*>(a_sound, kVolumeCurve) = &state->loudCurve;
				Field<Curve*>(a_sound, kDirectFilterCurve) = &state->directCurve;
				Field<Curve*>(a_sound, kReverbCurve) = &state->reverbCurve;
				Field<Curve*>(a_sound, kReverbFilterCurve) = &state->tailCurve;
			}
			state->heard = a_heard;
			state->placed = true;
			if (a_doorway) {
				state->doorway = *a_doorway;
				state->throughDoor = true;
			}
			// At once, before the engine is given the place: it may set the voice from it there and
			// then, and the attack of a footstep is most of the footstep.
			return Tune(a_sound, *state);
		}

		// Under muffledLock. What the engine had there goes back, which is usually null.
		void Clear(RE::BSGameSound* a_sound, const Muffle* a_state = nullptr)
		{
			Field<Curve*>(a_sound, kVolumeCurve) = a_state ? a_state->wasLoud : nullptr;
			Field<Curve*>(a_sound, kDirectFilterCurve) = a_state ? a_state->wasDirect : nullptr;
			Field<Curve*>(a_sound, kReverbCurve) = a_state ? a_state->wasReverb : nullptr;
			Field<Curve*>(a_sound, kReverbFilterCurve) = a_state ? a_state->wasTail : nullptr;
		}

		bool IsMuffled(RE::BSGameSound* a_sound)
		{
			std::shared_lock guard(muffledLock);
			return muffled.contains(a_sound);
		}

		void Unmuffle(RE::BSGameSound* a_sound)
		{
			if (!IsMuffled(a_sound)) {
				return;
			}
			std::unique_lock guard(muffledLock);
			if (const auto found = muffled.find(a_sound); found != muffled.end()) {
				Clear(a_sound, found->second.get());
				muffled.erase(found);
			}
		}

		enum class Kind
		{
			kSteps,
			kSpeech,
			kWork,
			kAmbience
		};

		// Under muffledLock. Speech is played from its file: no descriptor, no category.
		Kind KindOf(RE::BSGameSound* a_sound, bool a_impact)
		{
			if (a_impact) {
				return Kind::kSteps;
			}
			const auto* category = Field<const RE::BSISoundCategory*>(a_sound, kCategory);
			return !category ? Kind::kSpeech : ambience.contains(category) ? Kind::kAmbience : Kind::kWork;
		}

		// Under muffledLock. Sets both curves of one sound from where it is heard and the settings.
		Heard Tune(RE::BSGameSound* a_sound, Muffle& a_state)
		{
			const auto&        settings = Settings::Get();
			const auto         at = listener.load(std::memory_order_relaxed);
			const float        away = a_state.placed ? a_state.heard.GetDistance({ at.x, at.y, at.z }) : 0.0f;
			// XAudio2 reckons a cutoff against the sound's OWN rate, not the mix's: the highest it
			// takes is rate/6 (XAudio2CutoffFrequencyToRadians in the Windows SDK). The voice may
			// not be there at the first place, so the rate is asked for until it is.
			if (a_state.rate == 0) {
				VoiceDetails voice{};
				if (ReadVoice(a_sound, voice) && voice.inputSampleRate >= 8000 && voice.inputSampleRate <= 192000) {
					a_state.rate = voice.inputSampleRate;
				}
			}
			const float rate = a_state.rate > 0 ? static_cast<float>(a_state.rate) : kFallbackRate;
			const float cutoff = std::clamp(settings.muffleHz.load() * settings.MufflePart(away), 0.0f, rate / 6.0f);
			// 1 is the most X3DAudio gives, and it stands for that same rate/6.
			const float direct = std::clamp(cutoff * 6.0f / rate, 0.0f, 1.0f);
			const auto  kind = KindOf(a_sound, a_state.impact);
			const float echo = kind == Kind::kSteps    ? settings.reverbSteps :
			                   kind == Kind::kSpeech   ? settings.reverbSpeech :
			                   kind == Kind::kAmbience ? settings.reverbAmbience :
			                                             settings.reverbWork;
			// Left null, this field is the inverse square law over the whole three-by-three street,
			// and our own sliders could only scale what it had already taken down to nothing. The
			// fall is ours from here, and each pair of points is flat so that X3DAudio hands the
			// same number over at any distance of its own reckoning.
			//
			// Two distances go into it, not one. The way from the door out to the sound is the
			// street's own geometry; the way from the player in to the door is where the player
			// happens to be standing. As one straight line they cancelled each other out: walking
			// the last thousand units to the door took the same 0.16 off the level whether the
			// sound was by the door or across the market, and near the top of the range that is
			// two decibels -- not something anyone would call standing closer.
			const float out = a_state.throughDoor ? a_state.heard.GetDistance(a_state.doorway) : away;
			const float in = a_state.throughDoor ? a_state.doorway.GetDistance({ at.x, at.y, at.z }) : 0.0f;
			const float level = settings.LoudPart(out, in, a_state.reach);
			// The echo tail gets the same filter as the sound itself. X3DAudio's own default for it
			// is 0.75 whatever the distance, so a sound muffled to 900 Hz came back off the room's
			// walls brighter than it went out -- an echo of something that was never heard.
			for (int i = 0; i < 2; ++i) {
				a_state.loud[i].value = level;
				a_state.direct[i].value = direct;
				a_state.tail[i].value = direct;
				a_state.reverb[i].value = echo;
			}
			return { cutoff, echo, level };
		}

		float VolumeOf(RE::BSGameSound* a_sound)
		{
			Kind kind{};
			{
				std::shared_lock guard(muffledLock);
				const auto       found = muffled.find(a_sound);
				if (found == muffled.end()) {
					return 1.0f;
				}
				kind = KindOf(a_sound, found->second->impact);
			}
			const auto& settings = Settings::Get();
			if (!settings.streetHeard) {
				return 0.0f;
			}
			const auto& part = kind == Kind::kSteps    ? settings.stepsVolume :
			                   kind == Kind::kSpeech   ? settings.speechVolume :
			                   kind == Kind::kAmbience ? settings.ambienceVolume :
			                                             settings.workVolume;
			return (room ? settings.roomVolume.load() : settings.streetVolume.load()) * part.load();
		}

		// Hands the voice its volume, worked out from the sound's own, its category's and the game's;
		// the engine does it anew with every change of place.
		struct SetVolumeHook
		{
			static void Thunk(RE::BSGameSound* a_sound)
			{
				const float part = VolumeOf(a_sound);
				if (part == 1.0f) {
					func(a_sound);
					return;
				}
				auto&       volume = Field<float>(a_sound, kVolume);
				const float own = volume;
				volume = own * part;
				func(a_sound);
				volume = own;
			}
			static inline REL::Relocation<decltype(Thunk)> func;
		};

		struct DestroyHook
		{
			static void* Thunk(RE::BSGameSound* a_sound, std::uint32_t a_flags)
			{
				Unmuffle(a_sound);
				return func(a_sound, a_flags);
			}
			static inline REL::Relocation<decltype(Thunk)> func;
		};

		// Under lock.
		Playing* Track(std::uintptr_t a_key)
		{
			if (!tracked.contains(a_key) && tracked.size() >= kMaxTracked) {
				return nullptr;
			}
			auto& entry = tracked[a_key];
			entry.key = a_key;
			entry.touched = Clock::now();
			return &entry;
		}

		struct SetPositionHook
		{
			static void Thunk(RE::BSGameSound* a_sound, const RE::NiPoint3& a_position)
			{
				if (!enabled.load(std::memory_order_relaxed) || !Valid(a_position)) {
					func(a_sound, a_position);
					return;
				}
				RE::NiPoint3 place = a_position;
				RE::NiPoint3 from = a_position;
				bool         moved = Remap(a_position, place), impact = false;
				if (!moved) {
					if (const auto before = MovedFrom(a_position)) {
						from = *before;
						moved = impact = true;
						// The gate was given the door laid onto the player; the sound itself belongs
						// at the true place behind the door.
						if (const auto truly = ToHere(from)) {
							place = *truly;
						}
					}
				}
				// Before the engine takes the place: it may set the voice from it at once.
				Heard wall;
				if (moved) {
					wall = Hold(a_sound, impact, place, Doorway());
				} else {
					Unmuffle(a_sound);
				}
				func(a_sound, place);
				std::scoped_lock guard(lock);
				if (auto* entry = Track(reinterpret_cast<std::uintptr_t>(a_sound))) {
					if (entry->positions++ == 0) {
						entry->first = from;
					}
					entry->last = from;
					entry->remapped |= moved;
					if (moved) {
						// Kept here and not looked up at report time: a short sound is gone from
						// muffled by then, and the report said nothing of the wall for a quarter
						// of the street's sounds.
						entry->muffleHz = wall.cutoff;
						entry->reverb = wall.echo;
						entry->level = wall.level;
					}
				}
			}
			static inline REL::Relocation<decltype(Thunk)> func;
		};

		struct PlayHook
		{
			static void Thunk(RE::BSGameSound* a_sound)
			{
				func(a_sound);
				Playing read;
				if (!enabled.load(std::memory_order_relaxed) || !Read(a_sound, read) || (read.type & kTypeMusic) != 0) {
					return;
				}
				VoiceDetails voice{};
				const bool   voiceKnown = ReadVoice(a_sound, voice);
				if (voiceKnown) {
					Filter::Watch(VoiceOf(a_sound));
				}
				std::scoped_lock guard(lock);
				if (auto* entry = Track(reinterpret_cast<std::uintptr_t>(a_sound))) {
					entry->resource = read.resource;
					entry->type = read.type;
					entry->durationMs = read.durationMs;
					entry->category = read.category;
					entry->output = read.output;
					entry->voiceKnown = voiceKnown;
					entry->voiceFlags = voice.creationFlags;
					entry->voiceChannels = voice.inputChannels;
					entry->voiceRate = voice.inputSampleRate;
					entry->started = Clock::now();
					entry->played = true;
				}
			}
			static inline REL::Relocation<decltype(Thunk)> func;
		};
	}

	void Install()
	{
		const REL::Relocation<std::uintptr_t> vtable{ RE::VTABLE_BSXAudio2GameSound[0] };
		Hooks::RedirectVfunc(SetPositionHook::func, vtable.address(), 0x0F, SetPositionHook::Thunk);
		Hooks::RedirectVfunc(PlayHook::func, vtable.address(), 0x15, PlayHook::Thunk);
		Hooks::RedirectVfunc(SetVolumeHook::func, vtable.address(), 0x18, SetVolumeHook::Thunk);
		Hooks::RedirectVfunc(DestroyHook::func, vtable.address(), 0x01, DestroyHook::Thunk);
	}

	bool InstallEarly()
	{
		// First whole instructions of both functions, position independent, at least five bytes.
		constexpr std::array<std::uint8_t, 5> kImpactSE{ 0x48, 0x89, 0x5C, 0x24, 0x08 };         // mov [rsp+8], rbx
		constexpr std::array<std::uint8_t, 5> kImpactAE{ 0x48, 0x89, 0x5C, 0x24, 0x08 };         // the same
		constexpr std::array<std::uint8_t, 6> kEarshotSE{ 0x40, 0x53, 0x48, 0x83, 0xEC, 0x30 };  // push rbx; sub rsp, 30h
		constexpr std::array<std::uint8_t, 6> kEarshotAE{ 0x40, 0x53, 0x48, 0x83, 0xEC, 0x30 };  // the same

		const std::span<const std::uint8_t>   impactEntry = REL::Module::IsAE() ? std::span<const std::uint8_t>(kImpactAE) : std::span<const std::uint8_t>(kImpactSE);
		const std::span<const std::uint8_t>   earshotEntry = REL::Module::IsAE() ? std::span<const std::uint8_t>(kEarshotAE) : std::span<const std::uint8_t>(kEarshotSE);
		const REL::Relocation<std::uintptr_t> impact{ REL::RelocationID(35317, 36212) };
		const REL::Relocation<std::uintptr_t> earshot{ REL::RelocationID(32307, 33048) };
		bool ok = Hooks::HasBytes(impact.address(), impactEntry, "footsteps and hits");
		ok &= Hooks::HasBytes(earshot.address(), earshotEntry, "earshot of a sound");
		if (!ok) {
			return false;
		}
		Hooks::AtEntry(ImpactHook::original, impact.address(), impactEntry, ImpactHook::Thunk);
		Hooks::AtEntry(EarshotHook::original, earshot.address(), earshotEntry, EarshotHook::Thunk);
		return true;
	}

	std::optional<RE::NiPoint3> ToHere(const RE::NiPoint3& a_there)
	{
		RE::NiPoint3 place;
		return Remap(a_there, place) ? std::optional(place) : std::nullopt;
	}

	std::optional<RE::NiPoint3> ToThere(const RE::NiPoint3& a_there, const RE::NiPoint3& a_place)
	{
		if (!enabled.load(std::memory_order_relaxed)) {
			return std::nullopt;
		}
		std::shared_lock guard(mapLock);
		if (!remap || !there || !there->Contains(a_there)) {
			return std::nullopt;
		}
		return mapping.ToThere(a_place);
	}

	void SetAmbience(std::unordered_set<const RE::BSISoundCategory*> a_categories)
	{
		ambience = std::move(a_categories);
	}

	void UpdateTone()
	{
		if (const auto* player = RE::PlayerCharacter::GetSingleton()) {
			const auto place = player->GetPosition();
			listener.store({ place.x, place.y, place.z }, std::memory_order_relaxed);
		}

		// lock before muffledLock, as everywhere: the tally is kept up to date from here too.
		std::scoped_lock outer(lock);
		std::unique_lock guard(muffledLock);
		// A second is many times longer than the audio thread's own 66 ms round: by now nothing
		// holds the address of one of these.
		if (!shelved.empty()) {
			const auto now = Clock::now();
			std::erase_if(shelved, [now](const Shelved& a_shelved) { return now - a_shelved.when > 1s; });
		}
		for (auto& [sound, state] : muffled) {
			const auto wall = Tune(sound, *state);
			if (const auto found = tracked.find(reinterpret_cast<std::uintptr_t>(sound)); found != tracked.end()) {
				found->second.muffleHz = wall.cutoff;
				found->second.reverb = wall.echo;
				found->second.level = wall.level;
			}
		}
	}

	std::size_t Muffled()
	{
		std::shared_lock guard(muffledLock);
		return muffled.size();
	}

	Early TakeEarly()
	{
		return { impacts.exchange(0), made.exchange(0), checks.exchange(0), heard.exchange(0) };
	}

	void Start(const std::optional<Footprint>& a_there, const DoorMapping& a_mapping, bool a_remap, bool a_room)
	{
		{
			std::unique_lock guard(mapLock);
			there = a_there;
			mapping = a_mapping;
			remap = a_remap;
			room = a_room;
		}
		{
			std::scoped_lock guard(lock);
			tracked.clear();
		}
		ForgetMoved();
		positionless = 0;
		enabled = true;
	}

	void Pause()
	{
		enabled = false;
		{
			std::unique_lock guard(mapLock);
			there.reset();
			remap = false;
		}
		{
			std::unique_lock guard(muffledLock);
			const auto       now = Clock::now();
			for (auto& [sound, state] : muffled) {
				Clear(sound, state.get());
				shelved.push_back({ std::move(state), now });
			}
			muffled.clear();
		}
		// Whatever the player was carrying from the last space is of no use in the next one.
		ForgetMoved();
	}

	void Stop()
	{
		Pause();
		std::scoped_lock guard(lock);
		tracked.clear();
	}

	std::vector<Playing> Take(std::chrono::milliseconds a_settle)
	{
		std::vector<Playing> taken;
		const auto           now = Clock::now();
		std::scoped_lock     guard(lock);
		std::erase_if(tracked, [&](auto& a_entry) {
			auto& entry = a_entry.second;
			if (entry.played && now - entry.started >= a_settle) {
				// The tally goes on for a sound that lives on and is played again.
				if (entry.positions > 0) {
					taken.push_back(entry);
				} else {
					++positionless;
				}
				return true;
			}
			// Object gone, or its position is only kept up to date.
			return !entry.played && now - entry.touched > 5s;
		});
		return taken;
	}

	std::uint32_t TakePositionless()
	{
		return positionless.exchange(0);
	}
}
