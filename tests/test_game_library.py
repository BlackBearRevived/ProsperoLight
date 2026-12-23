# ps5-native-app-boilerplate - Games page: favourites, hidden apps, play times and sort orders.
# Copyright (C) 2026 ProsperoLight contributors
# SPDX-License-Identifier: GPL-3.0-or-later
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
KIT = ROOT/'third_party/ps5-homebrew-ui/src'

CODE = r'''
#include "launcher/game_order.hpp"
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstring>
using namespace prosperolight;
using namespace prosperolight::game_library;
extern "C" uint16_t moonlight_config_host_port(const moonlight_config_host_t *host)
{ return host && host->http_port ? host->http_port : 47989; }
struct App { int id; char name[64]; };
static App app(int id, const char *name) { App a{}; a.id=id; std::snprintf(a.name,sizeof(a.name),"%s",name); return a; }
static void favour(Library &l, const App &a, bool on=true) { assert(edit(l,a.id,a.name,[on](Entry &e){e.favourite=on;})); }
static void hide(Library &l, const App &a, bool on=true) { assert(edit(l,a.id,a.name,[on](Entry &e){e.hidden=on;})); }
static void play(Library &l, const App &a, long long at) { assert(edit(l,a.id,a.name,[at](Entry &e){e.played=at;})); }
static std::string ids(Library &l, const std::vector<App> &apps, int running=0, int asked=0)
{
 const auto entries=match(l,apps); std::string out;
 for (unsigned i : launcher::arranged(l,apps,entries,running,asked)) out+=(out.empty()?"":" ")+std::to_string(apps[i].id);
 return out;
}
static bool exists(const std::string &p) { FILE *f=std::fopen(p.c_str(),"rb"); if(f) std::fclose(f); return f!=nullptr; }
static void put(const std::string &p, const char *text) { FILE *f=std::fopen(p.c_str(),"wb"); std::fputs(text,f); std::fclose(f); }

int main(int, char **argv)
{
 std::snprintf(storage::g_paths.config,sizeof(storage::g_paths.config),"%s/config.bin",argv[1]);
 const std::vector<App> apps={app(1,"Tidewater"),app(2,"\xC3\x89lan"),app(3,"desktop"),app(4,"Echo"),app(5,"Zed")};

 // ---- sort orders, with favourites first in each ----
 {
  Library l; assert(ids(l,apps)=="1 2 3 4 5");
  l.sort=Sort::name; assert(ids(l,apps)=="3 4 2 1 5");
  l.sort=Sort::recent; assert(ids(l,apps)=="1 2 3 4 5");
  play(l,apps[3],100); play(l,apps[1],200); assert(ids(l,apps)=="2 4 1 3 5");
  favour(l,apps[4]); assert(ids(l,apps)=="5 2 4 1 3");
  favour(l,apps[3]); assert(ids(l,apps)=="4 5 2 1 3");
  l.sort=Sort::name; assert(ids(l,apps)=="4 5 3 2 1");
  l.sort=Sort::host; assert(ids(l,apps)=="4 5 1 2 3");
 }
 // ---- hidden apps ----
 {
  Library l; hide(l,apps[0]); hide(l,apps[2]);
  assert(ids(l,apps)=="2 4 5");
  assert(ids(l,apps,3)=="2 3 4 5");      // the running app
  assert(ids(l,apps,0,1)=="1 2 4 5");    // one a forwarder asked for
  l.show_hidden=true; assert(ids(l,apps)=="1 2 3 4 5");
  l.show_hidden=false; hide(l,apps[0],false); assert(ids(l,apps)=="1 2 4 5" && l.entries.size()==1);
  for (const App &a : apps) hide(l,a);
  assert(ids(l,apps).empty());
 }
 // ---- an app list that changed on the PC ----
 {
  Library l; favour(l,apps[1]); hide(l,apps[3]);
  // A new cover: a new id for the same name, taken over by the entry.
  std::vector<App> changed=apps; changed[1].id=77; changed[3].id=88;
  bool moved=false; auto found=match(l,changed,&moved);
  assert(moved && found[1]>=0 && l.entries[found[1]].favourite && l.entries[found[1]].id==77);
  assert(found[3]>=0 && l.entries[found[3]].hidden && found[0]<0);
  (void)match(l,changed,&moved); assert(!moved);
  // Reordered, then missing, then back.
  std::swap(changed[0],changed[1]); assert(ids(l,changed)=="77 1 3 5");
  const std::vector<App> without={apps[0]}; assert(ids(l,without)=="1" && l.entries.size()==2);
  assert(ids(l,changed)=="77 1 3 5");
  (void)match(l,std::vector<App>{},&moved); assert(!moved && l.entries.size()==2);
 }
 // ---- apps that share a name are told apart by id ----
 {
  const std::vector<App> twins={app(10,"Launcher"),app(11,"Launcher"),app(12,"Other")};
  Library l; favour(l,twins[1]); assert(ids(l,twins)=="11 10 12");
  hide(l,twins[0]); assert(ids(l,twins)=="11 12");
  // One got a new id: the entry left over is its own.
  std::vector<App> one=twins; one[0].id=20; assert(ids(l,one)=="11 12");
  // Both did: nothing says which is which.
  std::vector<App> both=twins; both[0].id=30; both[1].id=31; bool moved=false;
  const auto found=match(l,both,&moved); assert(!moved && found[0]<0 && found[1]<0);
 }
 // ---- comparing names ----
 assert(launcher::folded("\xC3\x89LAN")=="elan" && launcher::folded("Cafe\xCC\x81")==launcher::folded("caf\xC3\xA9"));
 assert(launcher::folded("STRASSE")==launcher::folded("stra\xC3\x9F" "e"));
 assert(launcher::folded("\xD0\x98\xD0\x93\xD0\xA0\xD0\x90")==launcher::folded("\xD0\xB8\xD0\xB3\xD1\x80\xD0\xB0"));
 assert(launcher::folded("ABC\xE3\x83")=="abc\xE3\x83"); // cut inside a character
 assert(launcher::folded("Baldur\xE2\x80\x99s")==launcher::folded("baldur's"));
 // ---- searching ----
 {
  const auto found=[&](Library &l,const char *text,int running=0)
  {
   std::string out;
   for (unsigned i : launcher::arranged(l,apps,match(l,apps),running,0,launcher::folded(text)))
    out+=(out.empty()?"":" ")+std::to_string(apps[i].id);
   return out;
  };
  Library l;
  assert(found(l,"")=="1 2 3 4 5" && found(l,"E")=="1 2 3 4 5");
  assert(found(l,"ELA")=="2" && found(l,"\xC3\xA9l")=="2" && found(l,"top")=="3" && found(l,"zzz").empty());
  assert(found(l,"d")=="1 3 5"); favour(l,apps[4]); assert(found(l,"d")=="5 1 3");
  l.sort=Sort::name; assert(found(l,"d")=="5 3 1");
  hide(l,apps[2]); assert(found(l,"d")=="5 1" && found(l,"d",3)=="5 3 1" && found(l,"echo",3)=="4");
  l.show_hidden=true; assert(found(l,"d")=="5 3 1");
 }
 // ---- the file ----
 {
  moonlight_config_host_t host{}; std::strcpy(host.address,"192.168.1.5");
  Library l=load(host); assert(l.entries.empty() && l.sort==Sort::host && !l.show_hidden);
  favour(l,apps[1]); play(l,app(9,"a|b"),1766361600); l.sort=Sort::recent; l.show_hidden=true;
  hide(l,app(-3,"two\nlines")); assert(save(host,l));
  const std::string by_address=host_games_path(host); assert(exists(by_address));
  // Another PC has its own.
  moonlight_config_host_t other=host; std::strcpy(other.address,"192.168.1.6"); assert(load(other).entries.empty());
  // The identity becomes known, then the address changes.
  std::strcpy(host.unique_id,"some-id"); assert(load(host).entries.size()==3);
  assert(record_start(host,2,apps[1].name,1766361700) && !exists(by_address) && exists(host_games_path(host)));
  std::strcpy(host.address,"192.168.1.99"); l=load(host);
  assert(l.sort==Sort::recent && l.show_hidden && l.entries.size()==3);
  assert(l.entries[0].favourite && l.entries[0].played==1766361700 && l.entries[0].name==apps[1].name);
  assert(l.entries[1].name=="a|b" && l.entries[1].played==1766361600);
  assert(l.entries[2].name=="two lines" && l.entries[2].id==-3 && l.entries[2].hidden);
  assert(!record_start(host,2,apps[1].name,0));
  // Damaged lines are skipped; an unknown version is not read.
  put(host_games_path(host),"PLG1 9 1\n10|5|0|Good\nxx|1|0|Bad\n01|7\n00|1|-4|Bad\n10|6|0|\n01|8|0|Also\n");
  l=load(host); assert(l.sort==Sort::host && l.show_hidden && l.entries.size()==2 && l.entries[1].id==8);
  put(host_games_path(host),"PLG2 1 1\n10|5|0|Good\n"); assert(load(host).entries.empty());
  host_preferences_remove(host); assert(!exists(host_games_path(host)));
 }
 // ---- a full library refuses another app and keeps the rest ----
 {
  Library l; for (int i=0;i<static_cast<int>(kEntriesMax);++i) l.entries.push_back({"n"+std::to_string(i),i+1,true});
  assert(!edit(l,99999,"one more",[](Entry &e){e.hidden=true;}) && l.entries.size()==kEntriesMax);
 }
 // ---- 300 apps are arranged far inside one 60 Hz frame ----
 {
  std::vector<App> many; Library l; l.sort=Sort::name;
  for (int i=0;i<300;++i) { many.push_back(app(i+1,("Game "+std::to_string(i*7919%300)).c_str())); play(l,many.back(),i+1); }
  const auto start=std::chrono::steady_clock::now();
  for (int i=0;i<20;++i) assert(launcher::arranged(l,many,match(l,many),0,0).size()==300);
  const auto each=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count()/20;
  std::printf("300 apps arranged in %.3f ms\n",each); assert(each<16.0);
 }
}
'''


class GameLibraryTests(unittest.TestCase):
    def test_matching_ordering_and_storage(self):
        cxx = shutil.which('clang++') or shutil.which('g++')
        cc = shutil.which('clang') or shutil.which('gcc')
        self.assertIsNotNone(cxx)
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder)
            (path/'check.cpp').write_text(CODE)
            subprocess.run([cc, '-std=c11', '-O1', '-w', '-I'+str(KIT), '-c',
                            str(KIT/'third_party/utf8proc/utf8proc.c'), '-o',
                            str(path/'utf8proc.o')], check=True)
            subprocess.run([cxx, '-std=c++20', '-O1', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            '-I'+str(ROOT/'include'), '-I'+str(ROOT/'src'), '-I'+str(KIT),
                            str(path/'check.cpp'), str(path/'utf8proc.o'),
                            '-o', str(path/'check')], check=True)
            subprocess.run([str(path/'check'), folder], check=True)

    def test_a_started_stream_is_recorded_after_the_pc_accepted_it(self):
        source = (ROOT/'src/moonlight_stream.cpp').read_text()
        self.assertEqual(source.count('game_library::record_start('), 1)
        self.assertLess(source.index('result = gs_start_app('),
                        source.index('game_library::record_start('))


if __name__ == '__main__':
    unittest.main()
