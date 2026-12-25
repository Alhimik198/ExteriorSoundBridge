#include "Filter.h"

#include "Settings.h"

namespace ESB::Filter
{
	namespace
	{
		// XAUDIO2_FILTER_PARAMETERS. Frequency is radian: 2 * sin(pi * cutoff / rate), and the rate
		// is the sound's own, so the cutoff it stands for is rate * asin(frequency / 2) / pi.
		struct Parameters
		{
			std::uint32_t type;
			float         frequency, oneOverQ;
		};

		// IXAudio2Voice, the same order in XAudio2 2.7 as later. Checked against the Windows SDK's
		// own xaudio2.h: GetVoiceDetails, SetOutputVoices, SetEffectChain, EnableEffect,
		// DisableEffect, GetEffectState, SetEffectParameters, GetEffectParameters, then these two.
		constexpr std::size_t kSetFilterParameters = 8;
		constexpr std::size_t kSetOutputFilterParameters = 10;
		// How many calls of each kind are written out in full; the rest are only counted. The audio
		// thread comes through here for every sound of the game, ours and the engine's alike.
		constexpr int kLinesEach = 8;

		using SetFilter = std::int32_t(__stdcall*)(void*, const Parameters*, std::uint32_t);
		using SetOutputFilter = std::int32_t(__stdcall*)(void*, void*, const Parameters*, std::uint32_t);

		SetFilter       originalDirect = nullptr;
		SetOutputFilter originalSend = nullptr;

		std::atomic<bool>          watching = false;
		std::atomic<std::uint32_t> directCalls = 0, directFailures = 0, sendCalls = 0, sendFailures = 0;
		std::atomic<int>           directLines = 0, sendLines = 0;

		const char* Kind(std::uint32_t a_type)
		{
			switch (a_type) {
			case 0:
				return "low pass";
			case 1:
				return "band pass";
			case 2:
				return "high pass";
			case 3:
				return "notch";
			case 4:
				return "low pass one pole";
			case 5:
				return "high pass one pole";
			default:
				return "?";
			}
		}

		// What a radian frequency means in Hz. The voice's own rate isn't to hand here, so the
		// number is given for the rates the game's sounds are kept at.
		std::string AsHertz(float a_frequency)
		{
			const auto cutoff = [a_frequency](float a_rate) { return a_rate * std::asin(std::clamp(a_frequency, 0.0f, 2.0f) / 2.0f) / std::numbers::pi_v<float>; };
			return std::format("{:.0f}/{:.0f}/{:.0f} Hz at 22050/32000/48000", cutoff(22050.0f), cutoff(32000.0f), cutoff(48000.0f));
		}

		std::string Outcome(std::int32_t a_result)
		{
			return a_result < 0 ? std::format("FAILED 0x{:08X}", static_cast<std::uint32_t>(a_result)) : "ok"s;
		}

		std::int32_t __stdcall DirectThunk(void* a_voice, const Parameters* a_parameters, std::uint32_t a_operation)
		{
			const std::int32_t result = originalDirect(a_voice, a_parameters, a_operation);
			directCalls.fetch_add(1, std::memory_order_relaxed);
			if (result < 0) {
				directFailures.fetch_add(1, std::memory_order_relaxed);
			}
			if (directLines.fetch_add(1, std::memory_order_relaxed) < kLinesEach && a_parameters) {
				logger::info("filter: the voice's own, {} at {:.4f} ({}), 1/Q {:.2f}, set {} on voice {:X} (operation {})", Kind(a_parameters->type), a_parameters->frequency,
					AsHertz(a_parameters->frequency), a_parameters->oneOverQ, Outcome(result), reinterpret_cast<std::uintptr_t>(a_voice), a_operation);
			}
			return result;
		}

		std::int32_t __stdcall SendThunk(void* a_voice, void* a_destination, const Parameters* a_parameters, std::uint32_t a_operation)
		{
			const std::int32_t result = originalSend(a_voice, a_destination, a_parameters, a_operation);
			sendCalls.fetch_add(1, std::memory_order_relaxed);
			if (result < 0) {
				sendFailures.fetch_add(1, std::memory_order_relaxed);
			}
			if (sendLines.fetch_add(1, std::memory_order_relaxed) < kLinesEach && a_parameters) {
				logger::info("filter: a way out, {} at {:.4f} ({}), 1/Q {:.2f}, set {} on voice {:X} into {:X} (operation {})", Kind(a_parameters->type), a_parameters->frequency,
					AsHertz(a_parameters->frequency), a_parameters->oneOverQ, Outcome(result), reinterpret_cast<std::uintptr_t>(a_voice), reinterpret_cast<std::uintptr_t>(a_destination),
					a_operation);
			}
			return result;
		}

		// The table itself, read apart from everything that has a destructor: __try takes no company.
		std::uintptr_t* TableOf(void* a_voice) noexcept
		{
			__try {
				return *reinterpret_cast<std::uintptr_t* const*>(a_voice);
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return nullptr;
			}
		}

		bool Readable(const std::uintptr_t* a_table) noexcept
		{
			__try {
				return a_table[kSetFilterParameters] != 0 && a_table[kSetOutputFilterParameters] != 0;
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return false;
			}
		}
	}

	void Watch(void* a_voice)
	{
		if (!a_voice || watching.load(std::memory_order_relaxed) || !Settings::Get().probeFilter) {
			return;
		}
		// Every source voice of one XAudio2 shares this table, so it is patched once. Not put back:
		// nothing of ours outlives the process, and the probe is meant to be off in a release.
		static std::once_flag once;
		std::call_once(once, [a_voice] {
			auto* const table = TableOf(a_voice);
			if (!table || !Readable(table)) {
				logger::warn("filter: the voices' table is not what was expected, the probe stays off");
				return;
			}
			// Both old pointers are taken from the table BEFORE either thunk is put in. Written the
			// other way round -- assigning what write_vfunc returns -- a thunk goes live one
			// statement before the pointer it calls is set, and the audio thread is in here some
			// two hundred times a second: it would have called through a null.
			originalDirect = reinterpret_cast<SetFilter>(table[kSetFilterParameters]);
			originalSend = reinterpret_cast<SetOutputFilter>(table[kSetOutputFilterParameters]);
			if (!originalDirect || !originalSend) {
				logger::warn("filter: the voices' table has no filter call where one was expected, the probe stays off");
				return;
			}
			REL::Relocation<std::uintptr_t> voices(reinterpret_cast<std::uintptr_t>(table));
			voices.write_vfunc(kSetFilterParameters, DirectThunk);
			voices.write_vfunc(kSetOutputFilterParameters, SendThunk);
			watching.store(true, std::memory_order_relaxed);
			logger::info("filter: watching XAudio2's two filter calls, over the voices' table at {:X}", reinterpret_cast<std::uintptr_t>(table));
		});
	}

	Seen Take()
	{
		return { directCalls.exchange(0), directFailures.exchange(0), sendCalls.exchange(0), sendFailures.exchange(0), watching.load(std::memory_order_relaxed) };
	}
}
