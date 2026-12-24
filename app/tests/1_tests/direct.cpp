#include <windows.h>
#include "../../src/repository.h"
#include <fstream>
#include <iostream>
int main(int argc,char** argv){
 auto dir=std::filesystem::current_path();
 if(dir.filename()==L"測試 folder"){std::ofstream("ok.txt")<<"ok";return 0;}
 auto p=dir/L"測試 folder"/L"tool test.exe";
 if(argc!=2)return 99;
 std::string name=argv[1];
 bool matched=false;
 #define CASE(id) if(name==#id && (matched=true))
 CASE(launch_tool){
 std::filesystem::create_directories(p.parent_path());
 std::filesystem::copy_file("DirectTests.exe",p,std::filesystem::copy_options::overwrite_existing);
 std::filesystem::remove(p.parent_path()/"ok.txt");
 try{github::launch(nullptr,p);}catch(...){return 1;}
 for(int i=0;i<100 && !exists(p.parent_path()/L"ok.txt");++i)Sleep(50);
 if(!exists(p.parent_path()/L"ok.txt"))return 2;
 try{github::launch(nullptr,dir/L"missing.exe");return 3;}catch(const wchar_t*){}
 }
 if(!matched)return 99;
 std::cout<<"PASS "<<name<<std::endl;
 return 0;
}

