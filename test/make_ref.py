#!/usr/bin/env python3
# Knipt de functies letterlijk uit upd933.cpp en zet er een minimale MAME-stub omheen.
import sys, re, pathlib
src = pathlib.Path(sys.argv[1]).read_text()
def body(sig):
    i = src.index(sig); j = src.index("{", i); d = 0
    for k in range(j, len(src)):
        d += {"{":1, "}":-1}.get(src[k], 0)
        if d == 0: return src[i:k+1]
hdr = pathlib.Path(sys.argv[1]).with_suffix(".h").read_text()
structs = hdr[hdr.index("\tstatic constexpr unsigned NOTE_SHIFT"):hdr.index("\tTIMER_CALLBACK_MEMBER")]
start = body("void upd933_device::device_start()")
tables = start[start.index("for (int i = 0; i < 0x800"):start.index("m_cs = m_id = 1;")]
funcs = "\n".join(body(s) for s in ["void upd933_device::write(u8 data)", "u32 upd933_device::env_rate",
    "s16 upd933_device::update(int vnum)", "void upd933_device::env_t::update()", "void upd933_device::update_pitch_step"])
pathlib.Path(sys.argv[2]).write_text('''#include <cstdint>
#include <cmath>
#include <array>
#include <algorithm>
#include <numbers>
using u8=uint8_t; using u16=uint16_t; using u32=uint32_t; using s16=int16_t; using s32=int32_t;
#define BIT1(x,n) (((x)>>(n))&1)
#define BIT2(x,n,w) (((x)>>(n))&((1u<<(w))-1))
#define PICK(a,b,c,N,...) N
#define BIT(...) PICK(__VA_ARGS__,BIT2,BIT1)(__VA_ARGS__)
static u16 g_lfsr = 0xACE1;
struct Stub { int rand(){ g_lfsr=(u16)((g_lfsr>>1)^(-(g_lfsr&1)&0xB400)); return (g_lfsr&1)?-1:0; }
              const char* describe_context(){return "";} void update(){} };
static Stub g_stub;
static Stub& machine(){return g_stub;}
template<class...A> void logerror(A...){}
struct upd933_device {
''' + structs + '''
 s16 update(int); u32 env_rate(u8) const; void update_pitch_step(int); void write(u8);
 Stub* m_stream=&g_stub; u8 m_cs=0; u8 m_sound_data[2]={0}; u8 m_sound_data_pos=0;
 std::array<u16,256> m_sound_regs{};
 u16 m_cosine[0x800]; u32 m_pitch[0x80]; u16 m_pitch_fine[0x200]; u16 m_volume[0x200];
 u32 m_sample_count=0; s16 m_last_sample=0;
 std::array<voice_t,8> m_voice{}; std::array<env_t,8> m_dca{},m_dco{},m_dcw{};
 upd933_device(){ ''' + tables + ''' }
 void reg(u8 r,u16 v){ write(r); write(v>>8); write(v&0xff); }
 int render(){ static const int map[]={5,0,7,2,1,4,3,6}; s32 s=0; for(int j:map) s+=update(j);
   m_sample_count++; return s>32767?32767:s<-32768?-32768:s; }
};
''' + funcs + "\n")
