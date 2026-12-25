#include "Text.h"

namespace ESB::Text
{
	namespace
	{
		std::atomic<const Phrases*> now = &kEnglish;
	}

	const Phrases& Now()
	{
		return *now.load(std::memory_order_relaxed);
	}

	void Use(std::string_view a_language)
	{
		// Anything else, a misspelling included, is English.
		const bool russian = a_language.size() >= 2 && (a_language[0] == 'r' || a_language[0] == 'R') && (a_language[1] == 'u' || a_language[1] == 'U');
		now.store(russian ? &kRussian : &kEnglish, std::memory_order_relaxed);
		logger::info("language: {}", russian ? "Russian" : "English");
	}
}
