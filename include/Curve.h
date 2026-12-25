#pragma once

// The curve of points read from the INI, and the reading of it. Nothing here knows the game, so
// this is the one piece the tests under tests/ can take whole and answer for.
#include <algorithm>
#include <charconv>
#include <cmath>
#include <ranges>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace ESB::Curve
{
	using Points = std::vector<std::pair<float, float>>;

	// Whitespace off both ends. from_chars takes none of it, and the example in the INI has a space
	// after every comma -- which is how the curve silently read as nothing for two whole versions.
	inline std::string_view Trim(std::string_view a_text)
	{
		const auto space = [](char a_char) { return a_char == ' ' || a_char == '\t' || a_char == '\r' || a_char == '\n'; };
		while (!a_text.empty() && space(a_text.front())) {
			a_text.remove_prefix(1);
		}
		while (!a_text.empty() && space(a_text.back())) {
			a_text.remove_suffix(1);
		}
		return a_text;
	}

	// A number that is the whole of what it was given, with nothing left over.
	inline bool Whole(std::string_view a_text, float& a_value)
	{
		const auto [end, error] = std::from_chars(a_text.data(), a_text.data() + a_text.size(), a_value);
		return error == std::errc{} && end == a_text.data() + a_text.size() && std::isfinite(a_value);
	}

	// "0:1.0, 2000:0.7, 6000:0.4" into points in order. Anything unreadable leaves it empty.
	inline Points Read(std::string_view a_text)
	{
		Points points;
		for (const auto piece : std::views::split(a_text, ',')) {
			const std::string_view item = Trim(std::string_view(piece.begin(), piece.end()));
			const auto             colon = item.find(':');
			if (colon == std::string_view::npos) {
				return {};
			}
			float distance = 0.0f, part = 0.0f;
			if (!Whole(Trim(item.substr(0, colon)), distance) || !Whole(Trim(item.substr(colon + 1)), part)) {
				return {};
			}
			points.emplace_back(std::max(distance, 0.0f), std::clamp(part, 0.0f, 4.0f));
		}
		std::ranges::sort(points, {}, &std::pair<float, float>::first);
		return points;
	}

	// Straight between the points, held at the ends. No points at all: everything in full.
	inline float PartAt(const Points& a_points, float a_distance)
	{
		if (a_points.empty()) {
			return 1.0f;
		}
		if (a_distance <= a_points.front().first) {
			return a_points.front().second;
		}
		for (std::size_t i = 1; i < a_points.size(); ++i) {
			const auto [farther, part] = a_points[i];
			if (a_distance <= farther) {
				const auto [nearer, before] = a_points[i - 1];
				const float span = farther - nearer;
				return span > 0.0f ? before + (part - before) * ((a_distance - nearer) / span) : part;
			}
		}
		return a_points.back().second;
	}
}
