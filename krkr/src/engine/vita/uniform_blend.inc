// Included into Yuri's ARM backend (tvpgl_arm.cpp) by cmake/YuriBackend.cmake.
//
// do_blend for source-alpha operations (do_SrcAlphaBranch), for layers whose
// pixels are mostly fully transparent or fully opaque, as full-screen layers
// are. The PSV's compositing is memory-bound and do_blend reads and writes
// the destination everywhere. Here a run of 32 transparent pixels leaves the
// destination untouched and 32 opaque ones overwrite it unread; other runs
// take do_blend's path. Results are identical. On the PSV the source must be
// read with NEON (ARM loads reach about a third of the bandwidth), and the
// test costs one NEON-to-ARM move per run, since each move stalls the A9.
template <typename CFunc, typename OPFunc>
static void do_blend_uniform(CFunc c_func, OPFunc branch, tjs_uint32 *dest, const tjs_uint32 *src, tjs_int len) {
	// It reads further ahead than do_blend, so a shifted self-blend would differ.
	if (dest != src && dest < src + len && src < dest + len) {
		do_blend(c_func, branch, dest, src, len);
		return;
	}
	tjs_uint32 *const end = dest + len;
	tjs_int pre = ((-(((tjs_int)(intptr_t)dest) & 7)) & 7) / sizeof(*dest);
	if (pre > len) pre = len;
	if (pre) {
		c_func(dest, src, pre);
		dest += pre;
		src += pre;
	}
	for (; dest + 32 <= end; dest += 32, src += 32) {
		for (int i = 0; i < 32; i += 8) __builtin_prefetch(src + 64 + i);
		uint8x8x4_t s[4];
		for (int i = 0; i < 4; ++i) s[i] = vld4_u8((const uint8_t *)(src + i * 8));
		const uint8x8_t any = vorr_u8(vorr_u8(s[0].val[3], s[1].val[3]), vorr_u8(s[2].val[3], s[3].val[3]));
		const uint8x8_t all = vand_u8(vand_u8(s[0].val[3], s[1].val[3]), vand_u8(s[2].val[3], s[3].val[3]));
		// Low half: some alpha is not 0. High half: some alpha is not 255.
		const uint64_t test = vget_lane_u64(vreinterpret_u64_u8(vpmax_u8(any, vmvn_u8(all))), 0);
		if (!(uint32_t)test) continue;
		if (!(test >> 32)) {
			for (int i = 0; i < 4; ++i) vst4_u8((uint8_t *)__builtin_assume_aligned(dest + i * 8, 8), s[i]);
			continue;
		}
		for (int i = 0; i < 4; ++i) {
			__builtin_prefetch(dest + 64 + i * 8, 1);
			uint8_t *d = (uint8_t *)__builtin_assume_aligned(dest + i * 8, 8);
			vst4_u8(d, branch(s[i], vld4_u8(d)));
		}
	}
	for (; dest + 8 <= end; dest += 8, src += 8) {
		__builtin_prefetch(src + 64);
		__builtin_prefetch(dest + 64, 1);
		uint8_t *d = (uint8_t *)__builtin_assume_aligned(dest, 8);
		vst4_u8(d, branch(vld4_u8((const uint8_t *)src), vld4_u8(d)));
	}
	if (dest < end) c_func(dest, src, end - dest);
}
