#pragma once

// A probe over XAudio2's own filter calls. The muffling is handed to the engine as X3DAudio curves,
// and what the engine then does with the coefficients is its own business: it may set the voice's
// filter, the filter of a send, or neither. Every voice of the game says it was created without
// XAUDIO2_VOICE_USEFILTER, and without that flag SetFilterParameters fails, so until these two
// calls are watched we don't know whether the muffling reaches the sound at all.
namespace ESB::Filter
{
	struct Seen
	{
		std::uint32_t direct = 0;        // SetFilterParameters: the voice's own filter
		std::uint32_t directFailed = 0;  // of those, the ones that returned an error
		std::uint32_t send = 0;          // SetOutputFilterParameters: the filter of a way out
		std::uint32_t sendFailed = 0;
		bool          watching = false;
	};

	// Patches the shared vtable of XAudio2's source voices, once, from the first voice it is given.
	// Off with bProbeFilter=0.
	void Watch(void* a_voice);

	// The tally since the last call, for the report.
	Seen Take();
}
