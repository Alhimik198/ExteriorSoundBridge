#pragma once

// The weather outside heard indoors: the weather's own loops (rain, snow, wind), played by us, since
// the sky stops them in an interior. Adapted from SeamlessSkyrim (src/Portal/WeatherSounds.cpp),
// GPL-3.0-or-later; unlike there the door may be shut and wind is played too. Main thread only.
namespace ESB::Weather
{
	// Every frame indoors. a_door: the door in the room; a_outside: its other side in the street.
	void Update(const RE::NiPoint3& a_door, RE::TESObjectREFR* a_outside);
	void Stop();
	// A sound of ours, built whatever its conditions say. False: the engine built none.
	bool BuildUnjudged(RE::BSSoundHandle& a_handle, RE::BGSSoundDescriptorForm* a_sound);
	// For the log: the weather, and each loop with its volume.
	[[nodiscard]] std::string Describe();
}
