/* Generated from libjpeg-turbo 3.2.2 jconfigint.h.in for NaviNet. */
#define BUILD  "1"

#define HIDDEN
#undef inline
#define INLINE  __inline__ __attribute__((always_inline))
#define THREAD_LOCAL  __thread
#define PACKAGE_NAME  "libjpeg-turbo"
#define VERSION  "3.2.2"

#if defined(__SIZEOF_SIZE_T__) && __SIZEOF_SIZE_T__ == 8
#define SIZEOF_SIZE_T  8
#else
#define SIZEOF_SIZE_T  4
#endif

#define HAVE_BUILTIN_CTZL 1
#define FALLTHROUGH  __attribute__((fallthrough));
#ifndef BITS_IN_JSAMPLE
#define BITS_IN_JSAMPLE  8
#endif
#define D_ARITH_CODING_SUPPORTED 1
#undef WITH_SIMD
#undef WITH_SIMDE
#undef WITH_PROFILE
