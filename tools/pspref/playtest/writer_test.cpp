// SPDX-License-Identifier: GPL-2.0-or-later
// Standalone actual-template controls. No game/codec/guest-state substitutes.
#include "PspllrPlaytestWriter.h"
#include <iostream>
#include <iterator>
#include <string>
using namespace PspllrPlaytest;
int main(int argc,char **argv) {
 if(argc!=2)return 2;
 const auto root=std::filesystem::u8path(argv[1]);
 if(!std::filesystem::create_directory(root))return 3;
 const std::vector<uint8_t> header{'P','P','R','E','P','L','A','Y'};
 {
  Writer writer;if(!writer.Open(root,header))return 4;
  Checkpoint one;one.seq=0;one.us=16666;one.buttons=0x2000;one.ram=7;
  Checkpoint two=one;two.seq=1;two.us=33333;two.buttons=0;
  if(!writer.Push(std::vector<uint8_t>{1,2,3},one,true))return 5;
  if(!writer.Push(std::vector<uint8_t>{4},two,true))return 6;
  writer.Close();if(!writer.Good())return 7;
 }
 std::ifstream events(root/"events.pprec",std::ios::binary);
 const std::string data((std::istreambuf_iterator<char>(events)),{});
 if(data!=std::string("PPREPLAY\1\2\3\4",12))return 8;
 std::ifstream checks(root/"checkpoints.jsonl");std::string a,b,c;
 if(!std::getline(checks,a)||!std::getline(checks,b)||std::getline(checks,c))return 9;
 if(a.find("\"seq\":0,")==std::string::npos||b.find("\"seq\":1,")==std::string::npos)return 10;
 {
  Writer bad;if(bad.Open(root/"absent"/"parent",header))return 11;
 }
 const auto over=root/"overflow";std::filesystem::create_directory(over);
 {
  Writer full;if(!full.Open(over,header))return 12;
  if(full.Push(std::vector<uint8_t>(17*1024*1024),{},false))return 13;
  full.Close();if(full.Good())return 14;
 }
 std::cout<<"PASS actual bounded writer order/drain/open-failure/overflow\n";
}
