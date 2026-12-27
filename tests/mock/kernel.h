/* mock of the parts of RISC OS that plat_riscos.c uses - for tests only */
typedef struct { int r[10]; } _kernel_swi_regs;
typedef struct { int errnum; char errmess[252]; } _kernel_oserror;
typedef struct { int load, exec, start, end; } _kernel_osfile_block;
_kernel_oserror *_kernel_swi(int n, _kernel_swi_regs *in, _kernel_swi_regs *out);
int _kernel_osfile(int op, const char *name, _kernel_osfile_block *b);
int _kernel_oscli(const char *s);
