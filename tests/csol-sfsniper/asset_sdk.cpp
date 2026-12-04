// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../native/csol/image_codec.cpp"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#pragma comment(lib,"bcrypt.lib")
#include <algorithm>
#include <array>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <sstream>
namespace {unsigned checks{},failures{};
void Check(bool v,const char* label){++checks;if(!v){++failures;std::cerr<<"FAIL "<<label<<'\n';}}
struct Provider{BCRYPT_ALG_HANDLE value{};~Provider(){if(value)BCryptCloseAlgorithmProvider(value,0);}};
}
int main(int argc,char** argv){try{
 if(argc!=3)throw std::runtime_error("pass prepared atlas and expected decoded SHA256");std::ifstream input(argv[1],std::ios::binary);
 if(!input)throw std::runtime_error("missing prepared atlas");const std::vector<unsigned char> bytes{std::istreambuf_iterator<char>(input),{}};
 Check(bytes.size()>18&&bytes[2]==10,"prepared artifact is lossless RLE TGA");
 const auto image=csol::DecodeTGA(std::as_bytes(std::span(bytes)));
 Check(image.Width==4096&&image.Height==4096&&image.RGBA.size()==67108864,"actual consumer decodes the complete atlas");
 Provider provider;Check(BCryptOpenAlgorithmProvider(&provider.value,BCRYPT_SHA256_ALGORITHM,nullptr,0)==0,"native SHA256 provider available");
 if(!provider.value)throw std::runtime_error("SHA256 provider unavailable");std::array<unsigned char,32> digest{};
 Check(BCryptHash(provider.value,nullptr,0,const_cast<unsigned char*>(image.RGBA.data()),ULONG(image.RGBA.size()),digest.data(),ULONG(digest.size()))==0,"hash actual decoded pixels");
 std::ostringstream hash;for(auto value:digest)hash<<std::hex<<std::setfill('0')<<std::setw(2)<<unsigned(value);
 Check(hash.str()==argv[2],"all 67108864 actual decoded RGBA bytes match the original-derived frame atlas");
 unsigned low=255,high=0;for(std::size_t i=3;i<image.RGBA.size();i+=4){low=std::min(low,unsigned(image.RGBA[i]));high=std::max(high,unsigned(image.RGBA[i]));}
 Check(low==0&&high==205,"original Bink transparency survives the runtime decoder");
 std::cout<<"{\"checks\":"<<checks<<",\"failures\":"<<failures<<"}\n";return failures?1:0;
 }catch(const std::exception& error){std::cerr<<error.what()<<'\n';std::cout<<"{\"checks\":0,\"failures\":1}\n";return 2;}}
