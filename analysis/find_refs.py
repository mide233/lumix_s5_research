import struct
d=open('third_part_information/program.bin','rb').read(); n=len(d)
targets={
 'audio_soundplay_get_data':0xBB4900,
 'TEST_TONE':0xE0429F,
 'KEY_SHUTTER_HALF':0xE042D6,
 'KEY_SHUTTER_FULL':0xE0437F,
 'AUD_MusicControl':0x1F8E8C,
 'aud_MusicStop':0x21D4AC,
 'AUDIO_soundplay_task':0x1F8400,
 'AUDIO_PlaySound':0x1F8438,
 'Panasonic':0x9C000,
 'MusicData?':0x0,
}
for name,off in targets.items():
    print(f'== {name} file {off:#x}')
    for base in (0,0x08000000,0x08400000,0x0A000000,0x06000000):
        W=base+off
        pat=struct.pack('<I',W)
        hits=[]; i=0
        while True:
            j=d.find(pat,i)
            if j<0: break
            hits.append(j); i=j+1
            if len(hits)>12: break
        if hits: print(f'   base {base:#x} W {W:#x}: hits {[hex(x) for x in hits]}')
