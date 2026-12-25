#pragma once

// Speech of the street's people heard indoors. The engine drops a line by the speaker's distance
// before its sound is made, and starts no talk between two people while the player is in another
// space: both measured here from the interior door's side. Needs the street mapped (SoundTap).
namespace ESB::Speech
{
	struct Tally
	{
		std::uint32_t lines = 0;    // lines of the street's people the engine measured
		std::uint32_t talks = 0;    // talks between them: distances asked for
		std::uint32_t inReach = 0;  // of those, within the usual 3000 of the player
	};

	// The sites are checked first; false: not the expected code, nothing is hooked.
	bool  Install();
	Tally Take();
}
