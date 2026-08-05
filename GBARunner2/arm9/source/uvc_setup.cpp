// GBARunner2 doesn't link standard libc — provide minimal implementations
// (compiled with -nostdlib -nodefaultlibs -fno-builtin)

typedef unsigned char u8;
typedef unsigned int u32;

extern "C" void* memcpy(void* dst, const void* src, u32 n)
{
    u8* d = (u8*)dst;
    const u8* s = (const u8*)src;
    while (n--) *d++ = *s++;
    return dst;
}

extern "C" void* memset(void* dst, int val, u32 n)
{
    u8* d = (u8*)dst;
    while (n--) *d++ = (u8)val;
    return dst;
}

// setup.s la llama incondicionalmente en el arranque; el commit de strip borró
// la implementación pero dejó la llamada, así que master no linkeaba. Stub
// vacío hasta que la Fase 2 restaure las color bars.
extern "C" void uvc_setup_colorbars(void)
{
}
