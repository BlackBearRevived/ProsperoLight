# ps5-native-app-boilerplate - Settings of one game: which value a stream uses, and the file.
# Copyright (C) 2026 ProsperoLight contributors
# SPDX-License-Identifier: GPL-3.0-or-later
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

CODE = r'''
#include "game_settings.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
using namespace prosperolight;
using namespace prosperolight::game_settings;
extern "C" uint16_t moonlight_config_host_port(const moonlight_config_host_t *host)
{ return host && host->http_port ? host->http_port : 47989; }
constexpr unsigned H264=MOONLIGHT_VIDEO_CODEC_H264, HEVC=MOONLIGHT_VIDEO_CODEC_HEVC, PYRO=MOONLIGHT_VIDEO_CODEC_PYROWAVE;
using Options=moonlight_stream_options_t;
using Bitrates=std::array<unsigned,3>;
struct App { int id; char name[64]; };
static App app(int id, const char *name) { App a{}; a.id=id; std::snprintf(a.name,sizeof(a.name),"%s",name); return a; }
static bool exists(const std::string &p) { FILE *f=std::fopen(p.c_str(),"rb"); if(f) std::fclose(f); return f!=nullptr; }
static void put(const std::string &p, const char *text) { FILE *f=std::fopen(p.c_str(),"wb"); std::fputs(text,f); std::fclose(f); }
static Options global(unsigned codec=HEVC, unsigned hdr=0, unsigned chroma=MOONLIGHT_CHROMA_420)
{
 Options o{}; o.video_codec=codec; o.hdr_enabled=hdr; o.chroma_sampling=chroma; o.bitrate_kbps=50000;
 o.stream_resolution=MOONLIGHT_STREAM_RESOLUTION_2160P; o.stream_fps=60; return o;
}
static Options final_of(const Settings &own, Options o, Bitrates pc={}) { resolve(own,pc,o); return o; }

int main(int, char **argv)
{
 std::snprintf(storage::g_paths.config,sizeof(storage::g_paths.config),"%s/config.bin",argv[1]);

 // ---- a game without settings follows the PC and the global settings, whatever they are ----
 for (unsigned codec : {H264,HEVC,PYRO}) for (unsigned hdr : {0u,1u,2u}) for (unsigned chroma : {0u,1u})
 {
  const Options g=global(codec,hdr,chroma), o=final_of({},g);
  assert(std::memcmp(&g,&o,sizeof(g))==0);
 }
 assert(final_of({},global(HEVC),{11,22,33}).bitrate_kbps==22000);
 assert(final_of({},global(H264,1),{11,22,33}).bitrate_kbps==22000); // HDR is sent as HEVC
 assert(final_of({},global(H264,MOONLIGHT_HDR_SDR10),{11,22,33}).bitrate_kbps==22000); // so is 10-bit SDR

 // HDR10 keeps the requested bitrate, including when switching from PyroWave to HEVC.
 {
  Options g=global(PYRO,MOONLIGHT_HDR_ON);
  g.bitrate_kbps=200000;
  Settings s; s.codec=HEVC;
  assert(final_of(s,g).bitrate_kbps==200000);
  assert(final_of(s,g,{0,80,200}).bitrate_kbps==80000);
  assert(final_of({},g,{0,80,200}).bitrate_kbps==200000);
  s.bitrate_mbps=200;
  assert(final_of(s,g,{0,80,200}).bitrate_kbps==200000);
 }

 // ---- the order: game, PC, global ----
 {
  Settings s; s.resolution=MOONLIGHT_STREAM_RESOLUTION_1080P; s.fps=120;
  Options o=final_of(s,global(),{0,80,300});
  assert(o.stream_resolution==MOONLIGHT_STREAM_RESOLUTION_1080P && o.stream_fps==120 && o.bitrate_kbps==80000);
  assert(o.video_codec==HEVC && !o.game.own);
  s.codec=PYRO; assert(final_of(s,global(),{0,80,300}).bitrate_kbps==300000); // the PC's, for the final codec
  s.codec=H264; assert(final_of(s,global(),{0,80,300}).bitrate_kbps==50000);
  s.bitrate_mbps=30; o=final_of(s,global(),{70,80,300});
  assert(o.bitrate_kbps==30000 && o.game.own==MOONLIGHT_GAME_OWN_BITRATE);
  s={}; s.pacing=0; s.mouse_mode=1; s.gyro_mode=2; o=final_of(s,global());
  assert(o.game.own==(MOONLIGHT_GAME_OWN_PACING|MOONLIGHT_GAME_OWN_MOUSE_MODE|MOONLIGHT_GAME_OWN_GYRO));
  assert(o.game.pacing==0 && o.game.mouse_mode==1 && o.game.gyro_mode==2);
 }

 // ---- a PyroWave preset: after the game's and the PC's own bitrate, for the final settings ----
 {
  using namespace moonlight::bitrate_preset;
  const auto with=[](const Settings &own, Options o, Bitrates pc={}) { resolve(own,pc,o,LowLatency); return o.bitrate_kbps; };
  Settings s;
  assert(with(s,global(PYRO))==170000 && with(s,global(HEVC))==50000);
  assert(with(s,global(PYRO),{0,80,300})==300000 && with(s,global(PYRO),{0,80,0})==170000);
  s.fps=120; s.hdr=1; assert(with(s,global(PYRO))==400000);
  s={}; s.codec=PYRO; assert(with(s,global(HEVC))==170000);
  s.codec=HEVC; assert(with(s,global(PYRO))==50000);
  s={}; s.bitrate_mbps=30; assert(with(s,global(PYRO),{0,80,300})==30000);
 }

 // ---- every combination of own and global values gives a stream that exists ----
 for (unsigned gc : {H264,HEVC,PYRO}) for (unsigned gh : {0u,1u,2u}) for (unsigned g4 : {0u,1u})
  for (int c=-1;c<3;++c) for (int h=-1;h<3;++h) for (int k=-1;k<2;++k)
  {
   if (gc==H264 && gh) continue; // Stream quality never saves it
   Settings s; if(c>=0) s.codec=c; if(h>=0) s.hdr=h; if(k>=0) s.chroma=k;
   const Options o=final_of(s,global(gc,gh,g4));
   assert(!(o.video_codec==H264 && o.hdr_enabled));
   if (c>=0||k>=0) assert(o.video_codec==PYRO || o.chroma_sampling==MOONLIGHT_CHROMA_420);
   if (c>=0) assert(o.video_codec==unsigned(c));           // the game's codec wins
   else if (h>0) assert(o.hdr_enabled==unsigned(h));                // then its HDR
   if (h==0) assert(!o.hdr_enabled);
  }

 // ---- the menu keeps the player's last choice and corrects the other one ----
 {
  Settings before, s; s.hdr=1;
  assert(correct(before,s,&Settings::hdr,global(H264))==Correction::hevc && s.codec==HEVC && s.hdr==1);
  before=s; s.codec=H264;
  assert(correct(before,s,&Settings::codec,global(H264))==Correction::hdr_off && s.codec==H264 && !s.hdr);
  // HDR for every PC, and a game in H.264: off, and back with the codec.
  before=s={}; s.codec=H264;
  assert(correct(before,s,&Settings::codec,global(HEVC,1))==Correction::hdr_off && !s.hdr);
  before=s; s.codec.reset();
  assert(correct(before,s,&Settings::codec,global(HEVC,1))==Correction::none && final_of(s,global(HEVC,1)).hdr_enabled);
  // Leaving PyroWave ends 4:4:4 and a bitrate only it can use.
  before={}; before.codec=PYRO; before.chroma=MOONLIGHT_CHROMA_444; before.bitrate_mbps=700; s=before; s.codec=HEVC;
  assert(correct(before,s,&Settings::codec,global())==Correction::none && !s.chroma && s.bitrate_mbps==300u);
  // HDR with PyroWave needs nothing else.
  before={}; before.codec=PYRO; s=before; s.hdr=1;
  assert(correct(before,s,&Settings::hdr,global(H264))==Correction::none && s.codec==PYRO);
 }

 // ---- 10-bit SDR needs the same codecs as HDR ----
 {
  Settings before, s; s.hdr=MOONLIGHT_HDR_SDR10;
  assert(correct(before,s,&Settings::hdr,global(H264))==Correction::hevc && s.codec==HEVC && s.hdr==MOONLIGHT_HDR_SDR10);
  before=s; s.codec=H264;
  assert(correct(before,s,&Settings::codec,global(H264))==Correction::hdr_off && !s.hdr);
  // One game in 10-bit SDR while the others stream HDR, and the other way round.
  s={}; s.hdr=MOONLIGHT_HDR_SDR10; assert(final_of(s,global(HEVC,1)).hdr_enabled==MOONLIGHT_HDR_SDR10);
  s.hdr=1; assert(final_of(s,global(PYRO,MOONLIGHT_HDR_SDR10)).hdr_enabled==1);
 }

 // ---- frame pacing and gyro without touching the saved values ----
 {
  Options o=global(); assert(stream_pacing(o)==0 && saved_gyro_mode()==0);
  assert(moonlight::save_presentation_mode(2)); assert(stream_pacing(o)==2);
  Settings s; s.pacing=1; o=final_of(s,o); assert(stream_pacing(o)==1 && moonlight::presentation_mode()==2);
  o.session_overrides.enabled=1; o.session_overrides.pacing=0; assert(stream_pacing(o)==0);
  const std::string extras=storage::setting_file("prosperolight-stream-extras.bin");
  FILE *f=std::fopen(extras.c_str(),"wb"); std::fwrite("PLX\1\0\0\0\0\0\2\0\0",1,12,f); std::fclose(f);
  assert(saved_gyro_mode()==2); put(extras,"PLX\1"); assert(saved_gyro_mode()==0);
 }

 // ---- the file ----
 {
  moonlight_config_host_t host{}; std::strcpy(host.address,"192.168.1.5");
  assert(load(host).entries.empty());
  Settings full; full.resolution=3; full.fps=75; full.codec=2; full.hdr=1; full.chroma=1;
  full.bitrate_mbps=450; full.pacing=2; full.mouse_mode=0; full.gyro_mode=1;
  assert(edit(host,7,"a|b = c",[&](Settings &s){ s=full; }));
  assert(edit(host,8,"Other",[](Settings &s){ s.hdr=0; }));
  assert(edit(host,8,"Other",[](Settings &s){ s.hdr=MOONLIGHT_HDR_SDR10; }) && load(host).entries[1].settings.hdr==2u);
  assert(edit(host,8,"Other",[](Settings &s){ s.hdr=0; }));
  const std::string by_address=host_game_settings_path(host); assert(exists(by_address));
  moonlight_config_host_t other=host; std::strcpy(other.address,"192.168.1.6"); assert(load(other).entries.empty());
  // The identity becomes known, then the address changes.
  std::strcpy(host.unique_id,"some-id"); assert(load(host).entries.size()==2);
  assert(edit(host,8,"Other",[](Settings &s){ s.fps=30; }) && !exists(by_address));
  std::strcpy(host.address,"192.168.1.99"); Store store=load(host);
  assert(store.entries.size()==2 && store.entries[0].settings==full && store.entries[0].name=="a|b = c");
  assert(store.entries[1].settings.hdr==0u && store.entries[1].settings.fps==30u && !store.entries[1].settings.codec);

  // A new cover (another id), a list without the game, and the game back again.
  std::vector<App> apps={app(70,"a|b = c"),app(8,"Other"),app(9,"Third")}; bool moved=false;
  auto found=game_library::match(store,apps,&moved);
  assert(moved && found[0]==0 && store.entries[0].id==70 && found[1]==1 && found[2]<0 && save(host,store));
  (void)game_library::match(store,std::vector<App>{apps[2]},&moved); assert(!moved && store.entries.size()==2);
  found=game_library::match(store,apps,&moved); assert(!moved && found[0]==0);

  // Reset: the entry goes, the other stays. The favourites are another file.
  game_library::Library library; assert(game_library::edit(library,70,"a|b = c",[](auto &e){ e.favourite=true; }));
  assert(game_library::save(host,library));
  assert(edit(host,70,"a|b = c",[](Settings &s){ s={}; })); store=load(host);
  assert(store.entries.size()==1 && store.entries[0].id==8);
  library=game_library::load(host); assert(library.entries.size()==1 && library.entries[0].favourite);

  // Damaged lines and values are left out one by one; an unknown version is not read.
  const std::string path=host_game_settings_path(host);
  put(path,"PLGS1\n5|fps=60 codec=9 later=1 hdr=x bitrate=99999999999 gyro=3 pacing= =1 mouse=1|Good\n"
           "x|fps=60|Bad\n6|fps=60\n7|fps=60|\n8||Nothing\n9|fps=20|Nothing\n\n10|chroma=1|Also\r\n11|fps=9");
  store=load(host); assert(store.entries.size()==2 && store.entries[0].id==5 && store.entries[1].name=="Also");
  Settings kept; kept.fps=60; kept.mouse_mode=1; assert(store.entries[0].settings==kept);
  put(path,"PLGS2\n5|fps=60|Good\n"); assert(load(host).entries.empty());
  put(path,""); assert(load(host).entries.empty());
  host_preferences_remove(host); assert(!exists(path));
 }
}
'''


class GameSettingsTests(unittest.TestCase):
    def test_values_combinations_and_storage(self):
        cxx = shutil.which('clang++') or shutil.which('g++')
        self.assertIsNotNone(cxx)
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder)
            (path/'check.cpp').write_text(CODE)
            subprocess.run([cxx, '-std=c++20', '-O1', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            '-I'+str(ROOT/'include'), str(path/'check.cpp'),
                            '-o', str(path/'check')], check=True)
            subprocess.run([str(path/'check'), folder], check=True)


if __name__ == '__main__':
    unittest.main()
