#pragma once

// Checked hook sites. Adapted from SeamlessSkyrim (src/Hooks.h), GPL-3.0-or-later.
// Unlike there, a site that isn't the expected code doesn't stop the game: the check fails, and
// the caller leaves the whole loader off.
namespace ESB::Hooks
{
	// Offsets for SE 1.5.97, AE before 1.6.629, AE before 1.7.99 and AE from 1.7.99.
	std::ptrdiff_t Offset(std::ptrdiff_t a_se, std::ptrdiff_t a_ae353, std::ptrdiff_t a_ae, std::ptrdiff_t a_ae1799);

	// A relative call at a_site that leads to a_callee, or out of the game's module (another mod's
	// hook, which ours then chains to).
	[[nodiscard]] bool IsCall(std::uintptr_t a_site, REL::RelocationID a_callee, std::string_view a_what);
	[[nodiscard]] bool HasBytes(std::uintptr_t a_site, std::span<const std::uint8_t> a_bytes, std::string_view a_what);

	template <class Original>
	void StoreOriginal(Original& a_original, std::uintptr_t a_target)
	{
		if constexpr (std::is_pointer_v<Original>) {
			a_original = reinterpret_cast<Original>(a_target);
		} else {
			a_original = a_target;
		}
	}

	// The original is stored before the hook goes live: other threads may already come through.
	template <class Original, class F>
	void RedirectCall(Original& a_original, std::uintptr_t a_site, F a_thunk)
	{
		StoreOriginal(a_original, a_site + 5 + *reinterpret_cast<const std::int32_t*>(a_site + 1));
		SKSE::GetTrampoline().write_call<5>(a_site, a_thunk);
	}

	// As RedirectCall, with one instruction run before the thunk: hands it a register's value.
	template <class Original, class F>
	void RedirectCallWith(Original& a_original, std::uintptr_t a_site, const std::array<std::uint8_t, 3>& a_before, F* a_thunk)
	{
		StoreOriginal(a_original, a_site + 5 + *reinterpret_cast<const std::int32_t*>(a_site + 1));
		auto& trampoline = SKSE::GetTrampoline();
		auto* stub = static_cast<std::uint8_t*>(trampoline.allocate(a_before.size() + 14));
		std::memcpy(stub, a_before.data(), a_before.size());
		const std::uint8_t jump[6] = { 0xFF, 0x25, 0x00, 0x00, 0x00, 0x00 };  // jmp [rip+0]
		std::memcpy(stub + a_before.size(), jump, sizeof(jump));
		const auto target = reinterpret_cast<std::uintptr_t>(a_thunk);
		std::memcpy(stub + a_before.size() + sizeof(jump), &target, sizeof(target));
		trampoline.write_call<5>(a_site, reinterpret_cast<std::uintptr_t>(stub));
	}

	template <class Original, class F>
	void RedirectVfunc(Original& a_original, std::uintptr_t a_vtable, std::size_t a_index, F a_thunk)
	{
		StoreOriginal(a_original, reinterpret_cast<const std::uintptr_t*>(a_vtable)[a_index]);
		REL::Relocation<std::uintptr_t>(a_vtable).write_vfunc(a_index, a_thunk);
	}

	// Takes a function over at its entry; a_entry: its first whole instructions, position independent.
	template <class F>
	void AtEntry(F*& a_original, std::uintptr_t a_target, std::span<const std::uint8_t> a_entry, std::type_identity_t<F>* a_thunk)
	{
		auto& trampoline = SKSE::GetTrampoline();
		auto* stub = static_cast<std::uint8_t*>(trampoline.allocate(a_entry.size() + 14));
		std::memcpy(stub, a_entry.data(), a_entry.size());
		const std::uint8_t jump[6] = { 0xFF, 0x25, 0x00, 0x00, 0x00, 0x00 };  // jmp [rip+0]
		std::memcpy(stub + a_entry.size(), jump, sizeof(jump));
		const std::uintptr_t resume = a_target + a_entry.size();
		std::memcpy(stub + a_entry.size() + sizeof(jump), &resume, sizeof(resume));
		a_original = reinterpret_cast<F*>(stub);
		trampoline.write_branch<5>(a_target, a_thunk);
	}
}
