#pragma once

namespace krkrvita {

// Every game logs at tkdlVerbose whatever its scripts request: while the engine
// is on trial, engine.log has to show which scenario line, macro and call a
// problem follows. The Vita log sink buffers lines in memory, so this costs the
// engine thread no storage call.
constexpr int vita_kag_effective_debug_level(int) noexcept
{
	return 2;
}

constexpr bool vita_kag_should_emit_log(
	int requested, int required) noexcept
{
	return vita_kag_effective_debug_level(requested) >= required;
}

} // namespace krkrvita
