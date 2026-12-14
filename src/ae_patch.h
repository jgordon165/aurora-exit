#ifndef AE_PATCH_H
#define AE_PATCH_H

// The PowerPC words of a function-entry hook, built without touching memory so the host tests can check them.
//
// The patch: the first AE_PATCH_WORDS words of the hooked function become a jump to the hook, through r11 and CTR,
// which a function's entry doesn't need (both are volatile in the 360's ABI):
//     lis r11, hook@h ; ori r11, r11, hook@l ; mtctr r11 ; bctr
// The trampoline: the words the patch replaced, then a jump back to the function past them, so calling the
// trampoline calls the original function. A relative b or bl among the saved words is rewritten as an absolute jump
// or call, since the trampoline is far from xam (an MSVC prologue often starts mflr r12 ; bl __savegprlr_NN).

#include <stddef.h>
#include <stdint.h>

enum {
	AE_PATCH_WORDS = 4,
	// The most a trampoline takes: four saved words, each rewritten as four, and the jump back.
	AE_TRAMPOLINE_WORDS = AE_PATCH_WORDS * 4 + 4,
};

typedef enum {
	AE_PATCH_OK = 0,
	// A relative conditional branch among the saved words: it would land somewhere else from the trampoline.
	AE_PATCH_CONDITIONAL_BRANCH = -1,
	// The saved words set CTR, which the jump back would clobber.
	AE_PATCH_USES_CTR = -2,
	// r11, r12 and r0 all appear in the saved words: no register is free for the jump back.
	AE_PATCH_NO_SCRATCH = -3,
	AE_PATCH_TOO_SMALL = -4,
} AePatchError;

// The patch words that jump to hook.
void ae_patch_entry(uint32_t out[AE_PATCH_WORDS], uint32_t hook);

// The trampoline for a function at target whose first words are saved. Returns the words written to out (at most
// AE_TRAMPOLINE_WORDS), or an AePatchError. *scratch gets the register it jumps back through.
int ae_build_trampoline(uint32_t *out, size_t capacity, const uint32_t saved[AE_PATCH_WORDS], uint32_t target,
	unsigned *scratch);

#endif
