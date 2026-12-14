#include "ae_patch.h"

enum {
	OPCODE_BC = 16,
	OPCODE_B = 18,
	OPCODE_31 = 31,
	// Extended opcode of mtspr under opcode 31, and CTR's SPR number.
	XO_MTSPR = 467,
	SPR_CTR = 9,
	BCTR = 0x4E800420,
	BCTRL = 0x4E800421,
};

static uint32_t lis(unsigned r, uint32_t value)
{
	return (15u << 26) | (r << 21) | (value >> 16);
}

static uint32_t ori(unsigned r, uint32_t value)
{
	return (24u << 26) | (r << 21) | (r << 16) | (value & 0xFFFF);
}

static uint32_t mtctr(unsigned r)
{
	return (31u << 26) | (r << 21) | (SPR_CTR << 16) | (XO_MTSPR << 1);
}

// lis ; ori ; mtctr ; bctr or bctrl through r, to address.
static size_t jump(uint32_t *out, unsigned r, uint32_t address, int link)
{
	out[0] = lis(r, address);
	out[1] = ori(r, address);
	out[2] = mtctr(r);
	out[3] = link ? BCTRL : BCTR;
	return 4;
}

void ae_patch_entry(uint32_t out[AE_PATCH_WORDS], uint32_t hook)
{
	(void)jump(out, 11, hook, 0);
}

// Whether any of the word's three register fields names r. Conservative: it also matches immediates whose bits
// happen to equal r, which costs at most a different scratch register.
static int mentions(uint32_t word, unsigned r)
{
	return ((word >> 21) & 31) == r || ((word >> 16) & 31) == r || ((word >> 11) & 31) == r;
}

static int sets_ctr(uint32_t word)
{
	if (word >> 26 != OPCODE_31 || ((word >> 1) & 0x3FF) != XO_MTSPR)
		return 0;
	// mtspr's SPR field is split: its low five bits first.
	const unsigned spr = ((word >> 16) & 31) | (((word >> 11) & 31) << 5);
	return spr == SPR_CTR;
}

int ae_build_trampoline(uint32_t *out, size_t capacity, const uint32_t saved[AE_PATCH_WORDS], uint32_t target,
	unsigned *scratch)
{
	if (capacity < AE_TRAMPOLINE_WORDS)
		return AE_PATCH_TOO_SMALL;
	static const unsigned candidates[] = { 11, 12, 0 };
	unsigned r = 32;
	for (size_t c = 0; c < sizeof candidates / sizeof candidates[0] && r == 32; c++) {
		int free = 1;
		for (size_t i = 0; i < AE_PATCH_WORDS; i++)
			if (mentions(saved[i], candidates[c]))
				free = 0;
		if (free)
			r = candidates[c];
	}
	if (r == 32)
		return AE_PATCH_NO_SCRATCH;

	size_t n = 0;
	for (size_t i = 0; i < AE_PATCH_WORDS; i++) {
		const uint32_t word = saved[i];
		const uint32_t opcode = word >> 26;
		const int absolute = (word >> 1) & 1;
		const int link = word & 1;
		const uint32_t here = target + (uint32_t)(i * 4);
		if (sets_ctr(word))
			return AE_PATCH_USES_CTR;
		if (opcode == OPCODE_BC && !absolute)
			return AE_PATCH_CONDITIONAL_BRANCH;
		if (opcode == OPCODE_B && !absolute) {
			// LI: a signed 24-bit word offset.
			int32_t offset = (int32_t)(word & 0x03FFFFFC);
			if (offset & 0x02000000)
				offset -= 0x04000000;
			n += jump(out + n, r, here + (uint32_t)offset, link);
			// A b without link is a tail jump: nothing after it runs, so no jump back.
			if (!link)
				goto done;
			continue;
		}
		out[n++] = word;
	}
	n += jump(out + n, r, target + AE_PATCH_WORDS * 4, 0);
done:
	*scratch = r;
	return (int)n;
}
