#include "krkrvita/kag_log_policy.hpp"

#include <cassert>

int main()
{
	using krkrvita::vita_kag_effective_debug_level;
	using krkrvita::vita_kag_should_emit_log;

	static_assert(vita_kag_effective_debug_level(0) == 2);
	static_assert(vita_kag_effective_debug_level(1) == 2);
	static_assert(vita_kag_effective_debug_level(2) == 2);
	static_assert(vita_kag_effective_debug_level(99) == 2);

	// Simple and verbose KAG diagnostics are emitted whatever the game requests.
	static_assert(vita_kag_should_emit_log(0, 1));
	static_assert(vita_kag_should_emit_log(0, 2));
	static_assert(vita_kag_should_emit_log(1, 2));
	static_assert(vita_kag_should_emit_log(2, 2));

	assert(vita_kag_should_emit_log(0, 1));
	assert(vita_kag_should_emit_log(0, 2));
	return 0;
}
