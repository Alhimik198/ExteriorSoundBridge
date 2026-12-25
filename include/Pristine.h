#pragma once

// The engine builds a reference's 3D as a copy of a loaded one of the same model, as it is at that
// moment: collision we made still would come along into every reference loaded after. A copy of a
// changed object is made with the flags the original had before.
// Adapted from SeamlessSkyrim (src/Portal/Pristine), GPL-3.0-or-later.
namespace ESB::Pristine
{
	void FlagsChanged(RE::bhkNiCollisionObject* a_collision, std::uint32_t a_before);
	void FlagsBack(RE::bhkNiCollisionObject* a_collision);
}
