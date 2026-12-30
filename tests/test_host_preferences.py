# ps5-native-app-boilerplate - Per-host preference and launch compatibility checks.
# Copyright (C) 2026 BlackBearReloaded
# SPDX-License-Identifier: GPL-3.0-or-later
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
class HostPreferencesTests(unittest.TestCase):
    def test_host_isolation_identity_migration_and_query_contract(self):
        code=r'''
#include "host_preferences.hpp"
#include "host_launch_options.h"
#include <cassert>
#include <cstring>
extern "C" unsigned short moonlight_config_host_port(const moonlight_config_host_t *host) {return host && host->http_port ? host->http_port : 47989;}
int main(int argc,char **argv) {
 std::snprintf(storage::g_paths.config,sizeof(storage::g_paths.config),"%s/config.bin",argv[1]);
 moonlight_config_host_t a{},b{};strcpy(a.address,"192.168.1.5");strcpy(b.address,"192.168.1.6");
 auto p=prosperolight::host_preferences(&a);
 assert(!p.extensions && p.vrr==0 && p.display==0 && p.scale==100 && p.optimize && p.mute_host && !p.quit_host);
 assert(!p.commands && p.commands_confirm==0);
 using prosperolight::NetworkMode;
 assert(p.network_mode==NetworkMode::Auto);
 assert(!p.match_ps5_display && p.fractional_refresh==0);
 const unsigned char legacy[]={'P','L','H',1,1,2,1,80,0,1,1};
 auto path1=prosperolight::host_preferences_path(a);
 FILE *old=fopen(path1.c_str(),"wb");assert(old);
 assert(fwrite(legacy,1,sizeof(legacy),old)==sizeof(legacy));fclose(old);
 p=prosperolight::host_preferences(&a);
 assert(p.network_mode==NetworkMode::Auto && p.extensions && p.vrr==2 && p.display==1 &&
        p.scale==80 && !p.optimize && p.mute_host && p.quit_host);
 assert(!p.match_ps5_display && p.fractional_refresh==0);
 const unsigned char v2[]={'P','L','H',2,1,2,1,80,0,1,1,2};
 old=fopen(path1.c_str(),"wb");assert(old);
 assert(fwrite(v2,1,sizeof(v2),old)==sizeof(v2));fclose(old);
 p=prosperolight::host_preferences(&a);
 assert(p.network_mode==NetworkMode::Remote && !p.match_ps5_display && p.fractional_refresh==0);
 p.match_ps5_display=true;p.fractional_refresh=3;
 assert(!prosperolight::host_preferences_save(a,p));
 p.fractional_refresh=2;
 p.extensions=true;p.vrr=2;p.display=2;p.scale=75;p.quit_host=true;
 assert(prosperolight::host_preferences_save(a,p));
 assert(prosperolight::host_preferences(&a).network_mode==NetworkMode::Remote);
 assert(prosperolight::host_preferences(&b).network_mode==NetworkMode::Auto);
 assert(!prosperolight::host_preferences(&b).match_ps5_display);
 b=a;b.http_port=48989;assert(!prosperolight::host_preferences(&b).extensions);
 strcpy(a.unique_id,"stable-host");
 const auto migrated=prosperolight::host_preferences_path(a);
 assert(prosperolight::host_preferences(&a,false).scale==75);
 FILE *probe=fopen(migrated.c_str(),"rb");assert(probe==nullptr);
 assert(prosperolight::host_preferences(&a).scale==75);
 assert(prosperolight::host_preferences(&a).network_mode==NetworkMode::Remote);
 p.network_mode=NetworkMode::Lan;
 assert(prosperolight::host_preferences(&a).match_ps5_display);
 assert(prosperolight::host_preferences(&a).fractional_refresh==2);
 p.fractional_refresh=1;
 assert(prosperolight::host_preferences_save(a,p));strcpy(a.address,"192.168.1.99");a.http_port=48989;
 assert(prosperolight::host_preferences(&a).scale==75);
 assert(prosperolight::host_preferences(&a).network_mode==NetworkMode::Lan);
 assert(prosperolight::host_preferences(&a).fractional_refresh==1);
 char query[160];gs_host_options_t options{false,1,1,75,15};
 gs_host_query(query,sizeof(query),&options,5);assert(query[0]==0);
 options.extensions=true;gs_host_query(query,sizeof(query),&options,5);
 assert(strcmp(query,"&psmap=5&clientVrrRequested=1&virtualDisplay=1&scaleFactor=75")==0);
 options.vrr=-1;options.virtual_display=-1;options.scale=100;
 gs_host_query(query,sizeof(query),&options,5);assert(strcmp(query,"&psmap=5")==0);
 gs_host_query(query,sizeof(query),&options,0);assert(strcmp(query,"&psmap=0")==0);
 options.vrr=0;options.virtual_display=0;gs_host_query(query,sizeof(query),&options,5);
 assert(strcmp(query,"&psmap=5&clientVrrRequested=0&virtualDisplay=0")==0);
 // Version 2 (network mode) still reads, with PC commands off.
 FILE *two=fopen(prosperolight::host_preferences_path(a).c_str(),"wb");assert(two);
 assert(fwrite(v2,1,sizeof(v2),two)==sizeof(v2));fclose(two);
 p=prosperolight::host_preferences(&a);
 assert(p.network_mode==NetworkMode::Remote && p.scale==80 && !p.commands && p.commands_confirm==0);
 // PC commands round-trip; a confirm mode past "Never" is refused.
 p.commands=true;p.commands_confirm=2;assert(prosperolight::host_preferences_save(a,p));
 p=prosperolight::host_preferences(&a);assert(p.commands && p.commands_confirm==2 && p.scale==80);
 p.commands_confirm=3;assert(!prosperolight::host_preferences_save(a,p));
 assert(prosperolight::host_preferences(&a).commands_confirm==2);
 // Version 3 (display matching) still reads, with PC commands off.
 const unsigned char v3[]={'P','L','H',3,1,2,1,80,0,1,1,2,1,2};
 FILE *three=fopen(prosperolight::host_preferences_path(a).c_str(),"wb");assert(three);
 assert(fwrite(v3,1,sizeof(v3),three)==sizeof(v3));fclose(three);
 p=prosperolight::host_preferences(&a);
 assert(p.match_ps5_display && p.fractional_refresh==2 && !p.commands && p.commands_confirm==0);
 const unsigned char bad[]={'P','L','H',4,1,2,1,80,0,1,1,2,1,2,1,3};
 FILE *four=fopen(prosperolight::host_preferences_path(a).c_str(),"wb");assert(four);
 assert(fwrite(bad,1,sizeof(bad),four)==sizeof(bad));fclose(four);
 assert(!prosperolight::host_preferences(&a).commands);
 // Version 4 (PC commands) still reads, with waking at start off and the global bitrate for every
 // codec; the settings round-trip.
 const unsigned char v4[]={'P','L','H',4,1,2,1,80,0,1,1,2,1,2,1,1};
 four=fopen(prosperolight::host_preferences_path(a).c_str(),"wb");assert(four);
 assert(fwrite(v4,1,sizeof(v4),four)==sizeof(v4));fclose(four);
 p=prosperolight::host_preferences(&a);
 using Bitrates=std::array<unsigned,3>;
 assert(p.commands && p.commands_confirm==1 && p.scale==80 && (p.bitrate_mbps==Bitrates{}));
 // Each codec keeps its own bitrate, for this PC only; one past the slider's end is refused.
 p.bitrate_mbps={40,300,1000};assert(prosperolight::host_preferences_save(a,p));
 assert((prosperolight::host_preferences(&a).bitrate_mbps==Bitrates{40,300,1000}));
 assert(prosperolight::host_preferences(&a).commands);
 moonlight_config_host_t c{};strcpy(c.address,"192.168.1.7");
 assert((prosperolight::host_preferences(&c).bitrate_mbps==Bitrates{}));
 p.bitrate_mbps[1]=1001;assert(!prosperolight::host_preferences_save(a,p));
 assert(prosperolight::host_preferences(&a).bitrate_mbps[1]==300);
 p.bitrate_mbps={};
 const unsigned char bad6[]={'P','L','H',6,1,2,1,80,0,1,1,2,1,2,1,1,1,40,0,233,3,0,0};
 four=fopen(prosperolight::host_preferences_path(a).c_str(),"wb");assert(four);
 assert(fwrite(bad6,1,sizeof(bad6),four)==sizeof(bad6));fclose(four);
 assert(!prosperolight::host_preferences(&a).commands);
 // Version 5 (waking at start) still reads, with the global bitrate for every codec.
 const unsigned char v5[]={'P','L','H',5,1,2,1,80,0,1,1,2,1,2,1,1,1};
 four=fopen(prosperolight::host_preferences_path(a).c_str(),"wb");assert(four);
 assert(fwrite(v5,1,sizeof(v5),four)==sizeof(v5));fclose(four);
 p=prosperolight::host_preferences(&a);
 assert(p.wake_at_start && p.commands && p.scale==80 && (p.bitrate_mbps==Bitrates{}));
 p.wake_at_start=false;p.bitrate_mbps={40,0,0};assert(prosperolight::host_preferences_save(a,p));
 p=prosperolight::host_preferences(&a);assert(!p.wake_at_start && (p.bitrate_mbps==Bitrates{40,0,0}));
 p.wake_at_start=true;assert(prosperolight::host_preferences_save(a,p));
 p=prosperolight::host_preferences(&a);assert(p.wake_at_start && p.commands && p.scale==80);
 assert((p.bitrate_mbps==Bitrates{40,0,0}));p.bitrate_mbps={};
 assert(!prosperolight::host_preferences(&b).wake_at_start);
 const unsigned char bad5[]={'P','L','H',5,1,2,1,80,0,1,1,2,1,2,1,1,2};
 four=fopen(prosperolight::host_preferences_path(a).c_str(),"wb");assert(four);
 assert(fwrite(bad5,1,sizeof(bad5),four)==sizeof(bad5));fclose(four);
 assert(!prosperolight::host_preferences(&a).wake_at_start && !prosperolight::host_preferences(&a).commands);
 // Idle disconnect round-trips and is off in version 6 files; a time past the list is refused.
 const unsigned char v6[]={'P','L','H',6,1,2,1,80,0,1,1,2,1,2,1,1,1,40,0,44,1,0,0};
 four=fopen(prosperolight::host_preferences_path(a).c_str(),"wb");assert(four);
 assert(fwrite(v6,1,sizeof(v6),four)==sizeof(v6));fclose(four);
 p=prosperolight::host_preferences(&a);
 assert(p.wake_at_start && (p.bitrate_mbps==Bitrates{40,300,0}) && p.idle_timeout==0 && !p.idle_quit);
 p.idle_timeout=5;p.idle_quit=true;assert(prosperolight::host_preferences_save(a,p));
 p=prosperolight::host_preferences(&a);
 assert(p.idle_timeout==5 && p.idle_quit && p.quit_host && (p.bitrate_mbps==Bitrates{40,300,0}));
 assert(prosperolight::host_preferences(&b).idle_timeout==0);
 p.idle_timeout=6;assert(!prosperolight::host_preferences_save(a,p));p.idle_timeout=0;
 assert(prosperolight::host_preferences(&a).idle_timeout==5);
 for(int at : {23,24}) {
  unsigned char bad7[25]={'P','L','H',7,1,2,1,80,0,1,1,2,1,2,1,1,1,40,0,44,1,0,0,0,0};bad7[at]=6;
  four=fopen(prosperolight::host_preferences_path(a).c_str(),"wb");assert(four);
  assert(fwrite(bad7,1,sizeof(bad7),four)==sizeof(bad7));fclose(four);
  assert(!prosperolight::host_preferences(&a).commands);
 }
 // Reconnecting is on in version 7 files, and round-trips from then on.
 const unsigned char v7[]={'P','L','H',7,1,2,1,80,0,1,1,2,1,2,1,1,1,40,0,44,1,0,0,5,1};
 four=fopen(prosperolight::host_preferences_path(a).c_str(),"wb");assert(four);
 assert(fwrite(v7,1,sizeof(v7),four)==sizeof(v7));fclose(four);
 p=prosperolight::host_preferences(&a);assert(p.reconnect && p.idle_timeout==5 && p.idle_quit);
 p.reconnect=false;assert(prosperolight::host_preferences_save(a,p));
 p=prosperolight::host_preferences(&a);assert(!p.reconnect && p.idle_timeout==5 && p.idle_quit);
 assert(prosperolight::host_preferences(&b).reconnect);
 unsigned char bad8[26]={'P','L','H',8,1,2,1,80,0,1,1,2,1,2,1,1,1,40,0,44,1,0,0,5,1,2};
 four=fopen(prosperolight::host_preferences_path(a).c_str(),"wb");assert(four);
 assert(fwrite(bad8,1,sizeof(bad8),four)==sizeof(bad8));fclose(four);
 assert(prosperolight::host_preferences(&a).idle_timeout==0);
 // Automatic bitrate round-trips next to it, and is off in files from before it.
 for(int version : {7,8}) {
  unsigned char old[26]={'P','L','H',7,1,2,1,80,0,1,1,2,1,2,1,1,1,40,0,44,1,0,0,2,1,0};old[3]=version;
  four=fopen(prosperolight::host_preferences_path(a).c_str(),"wb");assert(four);
  const size_t length=version==7?25:26;
  assert(fwrite(old,1,length,four)==length);fclose(four);
  p=prosperolight::host_preferences(&a);
  assert(p.commands && p.idle_timeout==2 && !p.auto_bitrate && p.reconnect==(version==7));
 }
 p.auto_bitrate=true;assert(prosperolight::host_preferences_save(a,p));
 p=prosperolight::host_preferences(&a);
 assert(p.auto_bitrate && !p.reconnect && p.idle_timeout==2 && p.idle_quit && (p.bitrate_mbps==Bitrates{40,300,0}));
 assert(!prosperolight::host_preferences(&b).auto_bitrate);
 assert(!p.frame_generation);
 for(unsigned mode=0;mode<=7;++mode){
    p.frame_generation=mode;
    assert(prosperolight::host_preferences_save(a,p));
    const auto restored=prosperolight::host_preferences(&a);
    assert(restored.frame_generation==(mode==5 ? 0 : mode));
    assert(restored.auto_bitrate && restored.bitrate_mbps==p.bitrate_mbps);
    assert(!prosperolight::host_preferences(&b).frame_generation);
 }
 p.frame_generation=8;
 assert(!prosperolight::host_preferences_save(a,p));
 // A v9 file ends after the auto-bitrate byte. Upgrades must leave generation off.
 unsigned char v9[27]{};
 auto current=prosperolight::host_preferences_path(a);
 auto in=fopen(current.c_str(),"rb");assert(in);
 assert(fread(v9,1,sizeof(v9),in)==sizeof(v9));fclose(in);
 v9[3]=9;
 auto out=fopen(current.c_str(),"wb");assert(out);
 assert(fwrite(v9,1,sizeof(v9),out)==sizeof(v9));fclose(out);
 p=prosperolight::host_preferences(&a);
 assert(!p.frame_generation && p.auto_bitrate && p.idle_timeout==2);
 // Removing the PC's settings also removes its command options.
 const auto commands=prosperolight::host_commands_path(a);
 FILE *list=fopen(commands.c_str(),"wb");assert(list);fputs("0100|Sleep\n",list);fclose(list);
 prosperolight::host_preferences_remove(a);
 FILE *gone=fopen(commands.c_str(),"rb");assert(gone==nullptr);
 p.commands_confirm=0;
 p.scale=49;assert(!prosperolight::host_preferences_save(a,p));
 prosperolight::host_preferences_remove(a);assert(!prosperolight::host_preferences(&a).extensions);
 const auto path=prosperolight::host_preferences_path(a);FILE *f=fopen(path.c_str(),"wb");fputs("broken",f);fclose(f);
 assert(!prosperolight::host_preferences(&a).extensions);
}'''
        compiler=shutil.which('clang++') or shutil.which('g++')
        self.assertIsNotNone(compiler)
        with tempfile.TemporaryDirectory() as tmp:
            src=Path(tmp)/'host.cpp';src.write_text(code);exe=Path(tmp)/'host'
            subprocess.run([compiler,'-std=c++20','-I'+str(ROOT/'include'),'-I'+str(ROOT/'src/gamestream'),str(src),'-o',str(exe)],check=True)
            subprocess.run([str(exe),tmp],check=True)
