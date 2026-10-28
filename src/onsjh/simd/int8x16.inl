/* -*- C++ -*-
*
*  int8x16.inl
*
*  Copyright (C) 2015-2016 jh10001 <jh10001@live.cn>
*
*  This program is free software; you can redistribute it and/or modify
*  it under the terms of the GNU General Public License as published by
*  the Free Software Foundation; either version 2 of the License, or
*  (at your option) any later version.
*
*  This program is distributed in the hope that it will be useful,
*  but WITHOUT ANY WARRANTY; without even the implied warranty of
*  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
*  GNU General Public License for more details.
*
*  You should have received a copy of the GNU General Public License
*  along with this program; if not, write to the Free Software
*  Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
*/
#ifndef __SIMD_H__
#error "This file must be included through simd.h"
#endif
#include "int16x8.h"

namespace simd {
	//Arithmetic
	inline uint8x16 operator+(uint8x16 a, uint8x16 b) {
		return vaddq_u8(a, b);
	}

	inline uint8x16 operator+=(uint8x16 &a, uint8x16 b) {
		return a = a + b;
	}

	inline uint8x16 adds(uint8x16 a, uint8x16 b) {
		return vqaddq_u8(a, b);
	}

	//Load
	inline uint8x16 load_a(const void *m) {
		return vld1q_u8(reinterpret_cast<const uint8_t*>(m));
	}

	inline uint8x16 load_u(const void *m) {
		return vld1q_u8(reinterpret_cast<const uint8_t*>(m));
	}

	//Logical
	inline uint8x16 operator|(uint8x16 a, uint8x16 b) {
		return vorrq_u8(a, b);
	}

	inline uint8x16 operator|=(uint8x16 &a, uint8x16 b) {
		return a = a | b;
	}

	//Set
	inline void setzero(uint8x16 &a) {
		a = veorq_u8(a, a);
	}

	//Store
	inline void store_a(void* m, uint8x16 a) {
		vst1q_u8(reinterpret_cast<uint8_t*>(m), a);
	}

	inline void store_u(void* m, uint8x16 a) {
		vst1q_u8(reinterpret_cast<uint8_t*>(m), a);
	}

	inline void store_u_32(void* m, uint8x16 a) {
#if defined(PSV)
		vst1q_lane_u32(reinterpret_cast<uint32_t*>(m), reinterpret_cast<uint32x4_t>(a.v_), 1);
#else
		vst1q_lane_u32(reinterpret_cast<uint32_t*>(m), a, 1);
#endif
	}

	//Swizzle
	inline uint16x8 widen_hi(uint8x16 a, uint8x16 b) {
		return vmovl_u8(vget_high_u8(a));
	}

	inline uint16x8 widen_lo(uint8x16 a, uint8x16 b) {
		return vmovl_u8(vget_low_u8(a));
	}
}