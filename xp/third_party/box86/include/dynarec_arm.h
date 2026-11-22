#ifndef __DYNAREC_ARM_H_
#define __DYNAREC_ARM_H_

typedef struct dynablock_s dynablock_t;
typedef struct x86emu_s x86emu_t;
typedef struct instsize_s instsize_t;

#define MAX_INSTS   2048    // OnVita: was 32760, 7 MB of static pass state; blocks stop at this size

void addInst(instsize_t* insts, size_t* size, int x86_size, int arm_size);

void CancelBlock(int need_lock);
void* FillBlock(dynablock_t* block, uintptr_t addr);

#endif //__DYNAREC_ARM_H_