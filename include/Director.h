#pragma once

// Decides when the space behind a door is loaded and let go, and writes the probe's report. Main thread.
namespace ESB::Director
{
	// For the menu. Counts are of the last report, the rest is at most half a second old.
	struct Status
	{
		struct Sound
		{
			std::string name, owner;
			float       distance = 0.0f, limit = 0.0f;
		};
		std::string        mode, street, weather;  // filled in from Text before they are shown
		std::size_t        muffled = 0;
		int                with3D = 0, high = 0, moving = 0;
		std::uint32_t      stepsMade = 0, steps = 0, lines = 0, talksNear = 0, talks = 0;
		float              frameMs = 0.0f;
		std::vector<Sound> sounds;  // the newest first
	};
	Status GetStatus();  // any thread

	void Install();
	void OnPreLoadGame();
	// A trip out of the space has been asked for and the frame hasn't ended: the last report is
	// taken now, while the player still stands where the sounds were heard.
	void OnSetOff();
	// The main menu or a new game: everything of ours let go, with no report.
	void OnResetGame(std::string_view a_reason);
}
