// The curve read from the INI and the walk between its points, answered for outside the game.
// Two of these cases are bugs that shipped: the spaces in our own example read as no curve at all,
// and a token with rubbish after the number read as the number.
#include "Curve.h"

#include <cstdio>
#include <format>

namespace
{
	int failures = 0;

	void Check(bool a_passed, const std::string& a_what)
	{
		if (!a_passed) {
			++failures;
			std::printf("FAIL  %s\n", a_what.c_str());
		}
	}

	std::string Shown(const ESB::Curve::Points& a_points)
	{
		std::string text;
		for (const auto& [distance, part] : a_points) {
			text += std::format("{}{:g}:{:g}", text.empty() ? "" : ", ", distance, part);
		}
		return text.empty() ? "(none)" : text;
	}

	void Reads(std::string_view a_text, std::string_view a_expected)
	{
		const auto shown = Shown(ESB::Curve::Read(a_text));
		Check(shown == a_expected, std::format("Read(\"{}\") = {}, expected {}", a_text, shown, a_expected));
	}

	void PartIs(const ESB::Curve::Points& a_points, float a_distance, float a_expected)
	{
		const float part = ESB::Curve::PartAt(a_points, a_distance);
		Check(std::abs(part - a_expected) < 0.0005f, std::format("PartAt({}, {:g}) = {:g}, expected {:g}", Shown(a_points), a_distance, part, a_expected));
	}
}

int main()
{
	using ESB::Curve::Read;

	// What the INI and both READMEs give as the example. This read as nothing until 0.4.3.
	Reads("0:1.0, 1500:0.7, 4000:0.45", "0:1, 1500:0.7, 4000:0.45");
	Reads("0:1.0,1500:0.7", "0:1, 1500:0.7");
	Reads("\t 0 : 1.0 \t", "0:1");
	Reads("600:0.5", "600:0.5");
	// Out of order comes back in order.
	Reads("4000:0.45, 0:1.0", "0:1, 4000:0.45");
	// Nothing readable means no curve, not a curve of the readable part.
	Reads("0abc:1.0", "(none)");
	Reads("0:1.0xyz", "(none)");
	Reads("0;1.0", "(none)");
	Reads("0:1.0, nonsense", "(none)");
	Reads("", "(none)");
	// Held inside what a multiplier may be.
	Reads("0:-1", "0:0");
	Reads("-500:9", "0:4");

	const auto three = Read("0:1.0, 1500:0.7, 4000:0.45");
	PartIs({}, 1234.0f, 1.0f);          // no curve: everything in full, at any distance
	PartIs(Read("0:0.5"), 9999.0f, 0.5f);  // one point: the same everywhere
	PartIs(three, 0.0f, 1.0f);
	PartIs(three, 750.0f, 0.85f);       // straight between the first two
	PartIs(three, 1500.0f, 0.7f);
	PartIs(three, 2750.0f, 0.575f);     // straight between the last two
	PartIs(three, 4000.0f, 0.45f);
	PartIs(three, 50000.0f, 0.45f);     // held at the far end
	PartIs(three, -10.0f, 1.0f);        // and at the near one
	// Two points at the same distance: the first of them, and no division by nothing. Which of the
	// two is a matter of taste; that the answer is one of them and not a NaN is not.
	PartIs(Read("1000:0.8, 1000:0.4"), 1000.0f, 0.8f);
	PartIs(Read("1000:0.8, 1000:0.4"), 1500.0f, 0.4f);
	PartIs(Read("0:1.0, 1000:0.8, 1000:0.4, 2000:0.2"), 1000.0f, 0.8f);

	std::printf(failures == 0 ? "curve: all cases passed\n" : "curve: %d case(s) FAILED\n", failures);
	return failures == 0 ? 0 : 1;
}
