#include "Speech.h"

#include "Hooks.h"
#include "Settings.h"
#include "SoundTap.h"

namespace ESB::Speech
{
	namespace
	{
		std::atomic<std::uint32_t> lines = 0, talks = 0, inReach = 0;

		// In the function that says a line (SE 36541, AE 37542): the listener's place, which the
		// speaker's is compared with. For someone in the street, the listener as if in the street.
		struct ListenerHook
		{
			static const RE::NiPoint3* Thunk(void* a_manager, const RE::Actor* a_speaker)
			{
				const auto* listener = original(a_manager);
				if (!listener || !a_speaker) {
					return listener;
				}
				const auto there = SoundTap::ToThere(a_speaker->GetPosition(), *listener);
				if (!there) {
					return listener;
				}
				++lines;
				thread_local RE::NiPoint3 place;
				place = *there;
				return &place;
			}
			static inline const RE::NiPoint3* (*original)(void*) = nullptr;
		};

		// What the game itself asks for, to scale our own distance against. Read once: a game
		// setting doesn't change under us.
		float Reach()
		{
			static const float theirs = [] {
				auto* const settings = RE::GameSettingCollection::GetSingleton();
				auto* const setting = settings ? settings->GetSetting("fDistancetoPlayerforConversations") : nullptr;
				const float value = setting ? setting->GetFloat() : 0.0f;
				logger::info("speech: the game talks within {:.0f}", value);
				return std::isfinite(value) && value > 0.0f ? value : 0.0f;
			}();
			return theirs;
		}

		// The squared distance between two references, FLT_MAX between an interior and any other
		// cell. Redirected only where a talk between two people asks how far the player is: the AI
		// asks the same function in some ninety other places.
		template <int I>
		struct TalkDistanceHook
		{
			static float Thunk(RE::TESObjectREFR* a_first, RE::TESObjectREFR* a_second, bool a_third, bool a_fourth)
			{
				auto* const player = RE::PlayerCharacter::GetSingleton();
				auto* const other = a_first == player ? a_second : a_second == player ? a_first : nullptr;
				if (other) {
					if (const auto place = SoundTap::ToHere(other->GetPosition())) {
						const float squared = player->GetPosition().GetSquaredDistance(*place);
						++talks;
						const float reach = Settings::Get().talkDistance;
						inReach += squared <= reach * reach ? 1 : 0;
						// The engine goes on to weigh this against its own fDistancetoPlayerforConversations,
						// so handing it the plain distance left fTalkDistance counting in the log and
						// doing nothing in the game. Scaled, the engine's own comparison comes out the
						// same as a comparison against fTalkDistance.
						const float theirs = Reach();
						return reach > 0.0f && theirs > 0.0f ? squared * (theirs * theirs) / (reach * reach) : squared;
					}
				}
				return original(a_first, a_second, a_third, a_fourth);
			}
			static inline float (*original)(RE::TESObjectREFR*, RE::TESObjectREFR*, bool, bool) = nullptr;
		};
	}

	bool Install()
	{
		const auto site = [](std::uint64_t a_se, std::uint64_t a_ae, std::ptrdiff_t a_seOffset, std::ptrdiff_t a_aeOffset) {
			return REL::RelocationID(a_se, a_ae).address() + (REL::Module::IsAE() ? a_aeOffset : a_seOffset);
		};
		const auto line = site(36541, 37542, 0x22F, 0x234);
		const auto mayTalk = site(38329, 39304, 0xE5, 0xE2);
		const auto startTalk = site(38606, 39637, 0x779, 0x792);

		const REL::RelocationID listener(66447, 67710), distance(19397, 19824);
		bool ok = Hooks::IsCall(line, listener, "speech: where the listener is");
		ok &= Hooks::IsCall(mayTalk, distance, "speech: may two people talk");
		ok &= Hooks::IsCall(startTalk, distance, "speech: two people start to talk");
		if (!ok) {
			return false;
		}
		// The caller keeps the speaker in r14, in both versions, from its start to its end: handed on
		// as a second argument.
		constexpr std::array<std::uint8_t, 3> kSpeaker{ 0x4C, 0x89, 0xF2 };  // mov rdx, r14
		Hooks::RedirectCallWith(ListenerHook::original, line, kSpeaker, ListenerHook::Thunk);
		Hooks::RedirectCall(TalkDistanceHook<0>::original, mayTalk, TalkDistanceHook<0>::Thunk);
		Hooks::RedirectCall(TalkDistanceHook<1>::original, startTalk, TalkDistanceHook<1>::Thunk);
		return true;
	}

	Tally Take()
	{
		return { lines.exchange(0), talks.exchange(0), inReach.exchange(0) };
	}
}
