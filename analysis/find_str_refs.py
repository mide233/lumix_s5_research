import struct
d=open('third_part_information/program.bin','rb').read(); n=len(d)
targets={
 'soundplay_get_data':0xBB4900,
 'TEST_TONE':0xE0429F,
 'KEY_SHUTTER_HALF':0xE042D6,
 'KEY_SHUTTER_FULL':0xE0437F,
 'AUD_MusicControl':0x1F8E8C,
 'aud_MusicStop':0x21D4AC,
 'AUDIO_soundplay_task':0x1F8400,
 'AUDIO_PlaySound':0x1F8438,
 'PlaySoundLoopStart':0x1F9D08,
}
# 1) absolute pointers with any plausible base high byte
print('=== absolute pointer candidates (low24 match) ===')
for name,S in targets.items():
    out=[]
    for off in range(0,n-3,4):
        W=struct.unpack_from('<I',d,off)[0]
        if (W & 0x00FFFFFF)==(S & 0x00FFFFFF) and (W>>24) in (0x06,0x08,0x0a,0x09,0x07,0x05):
            out.append((off,W))
    print(name,hex(S),[(hex(o),hex(w)) for o,w in out[:20]])

# 2) Thumb adr/add-pc refs
print('=== thumb adr/add pc refs (2-byte aligned) ===')
for name,S in targets.items():
    out=[]
    for off in range(0,n-1,2):
        h=struct.unpack_from('<H',d,off)[0]
        if (h & 0xF800) in (0xA000,0xA800):
            imm=(h & 0xFF)*4
            pc=(off+4) & ~3
            t=pc+imm
            if abs(t-S)<=8:
                rd=(h>>8)&7
                out.append((off,h,t,rd))
    print(name,hex(S),[ (hex(o),hex(h),hex(t),'r%d'%r) for o,h,t,r in out[:20]])
