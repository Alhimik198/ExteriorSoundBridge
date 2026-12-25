#include "Hooks.h"

namespace ESB::Hooks
{
	namespace
	{
		std::string BytesAt(std::uintptr_t a_site)
		{
			std::string text;
			for (int i = 0; i < 8; ++i) {
				text += std::format("{:02X} ", reinterpret_cast<const std::uint8_t*>(a_site)[i]);
			}
			return text;
		}

		bool InGame(std::uintptr_t a_address)
		{
			const auto  base = REL::Module::get().base();
			const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
			const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
			return a_address >= base && a_address < base + nt->OptionalHeader.SizeOfImage;
		}
	}

	std::ptrdiff_t Offset(std::ptrdiff_t a_se, std::ptrdiff_t a_ae353, std::ptrdiff_t a_ae, std::ptrdiff_t a_ae1799)
	{
		if (!REL::Module::IsAE()) {
			return a_se;
		}
		const auto version = REL::Module::get().version();
		if (version < REL::Version(1, 6, 629, 0)) {
			return a_ae353;
		}
		return version >= REL::Version(1, 7, 99, 0) ? a_ae1799 : a_ae;
	}

	bool IsCall(std::uintptr_t a_site, REL::RelocationID a_callee, std::string_view a_what)
	{
		const auto* code = reinterpret_cast<const std::uint8_t*>(a_site);
		if (code[0] != 0xE8) {
			logger::error("hooks: {}: no call at the site ({})", a_what, BytesAt(a_site));
			return false;
		}
		const auto target = a_site + 5 + *reinterpret_cast<const std::int32_t*>(code + 1);
		if (target == a_callee.address()) {
			return true;
		}
		if (InGame(target)) {
			logger::error("hooks: {}: the call leads to another game function", a_what);
			return false;
		}
		logger::info("hooks: {}: already hooked by another mod, chained", a_what);
		return true;
	}

	bool HasBytes(std::uintptr_t a_site, std::span<const std::uint8_t> a_bytes, std::string_view a_what)
	{
		if (std::memcmp(reinterpret_cast<const void*>(a_site), a_bytes.data(), a_bytes.size()) == 0) {
			return true;
		}
		logger::error("hooks: {}: unexpected code ({})", a_what, BytesAt(a_site));
		return false;
	}
}
