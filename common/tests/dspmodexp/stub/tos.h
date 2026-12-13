/* tests/dspmodexp's stand-in for tos.h: dsprsa.c compiled on the build
   machine to read the words dsp_rsa_public makes. Dsp_Lock answers -1, so it
   stops there, its io_words filled, before touching any hardware. */
#ifndef TOS_H
#define TOS_H
static long trap14_w(short f) { (void)f; return -1; }
static long trap14_ww(short f, short a) { (void)f; (void)a; return 0; }
static long tos_supexec(void *f) { (void)f; return 0; }
#define Supexec(f) tos_supexec((void *)(f))
#endif
