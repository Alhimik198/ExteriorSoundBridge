#include "Pristine.h"

// Adapted from SeamlessSkyrim (src/Portal/Pristine.cpp), GPL-3.0-or-later.
namespace ESB::Pristine
{
	namespace
	{
		using CreateClone = RE::NiObject* (*)(RE::NiObject*, RE::NiCloningProcess&);
		constexpr std::size_t kCreateClone = 0x17;

		std::mutex                                           lock;  // the copies are made on loader threads
		std::unordered_map<const RE::NiObject*, std::uint32_t> changed;
		std::unordered_map<std::uintptr_t, CreateClone>      originals;  // by vtable

		std::uintptr_t VtableOf(const RE::NiObject* a_object)
		{
			return *reinterpret_cast<const std::uintptr_t*>(a_object);
		}

		RE::NiObject* CreateCloneThunk(RE::NiObject* a_original, RE::NiCloningProcess& a_cloning)
		{
			CreateClone original = nullptr;
			{
				std::scoped_lock guard(lock);
				original = originals.at(VtableOf(a_original));
			}
			auto*            copy = original(a_original, a_cloning);
			std::scoped_lock guard(lock);
			if (const auto found = changed.find(a_original); copy && found != changed.end()) {
				*reinterpret_cast<std::uint32_t*>(&static_cast<RE::bhkNiCollisionObject*>(copy)->flags) = found->second;
			}
			return copy;
		}
	}

	void FlagsChanged(RE::bhkNiCollisionObject* a_collision, std::uint32_t a_before)
	{
		const auto       vtable = VtableOf(a_collision);
		std::scoped_lock guard(lock);
		changed.insert_or_assign(a_collision, a_before);
		if (!originals.contains(vtable)) {
			// Listed before the slot is written: the thunk looks its original up there.
			originals.emplace(vtable, reinterpret_cast<const CreateClone*>(vtable)[kCreateClone]);
			REL::Relocation<std::uintptr_t>(vtable).write_vfunc(kCreateClone, &CreateCloneThunk);
		}
	}

	void FlagsBack(RE::bhkNiCollisionObject* a_collision)
	{
		std::scoped_lock guard(lock);
		changed.erase(a_collision);
	}
}
