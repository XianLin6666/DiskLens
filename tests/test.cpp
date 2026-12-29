#include "scanner.hpp"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
namespace fs=std::filesystem;
struct Temp {
    fs::path dir=fs::temp_directory_path()/("disklens-test-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Temp(){ if(!fs::create_directory(dir)) throw std::runtime_error("temp unavailable"); }
    ~Temp(){ std::error_code ec; fs::remove_all(dir,ec); }
};
void put(const fs::path& p, const std::string& s){
    fs::create_directories(p.parent_path()); std::ofstream f(p,std::ios::binary);
    f.write(s.data(),(std::streamsize)s.size()); f.close(); if(!f)throw std::runtime_error("write failed");
}
int checks=0;
void check(bool b,const char* what) {
    if(!b) throw std::runtime_error(what);
    std::cout<<"PASS "<<++checks<<"  "<<what<<"\n";
}
int main() try {
    Temp t; const auto root=t.dir;
    check(disk::scan(root).count==0,"empty directory");
    bool bad=false;
    try { disk::scan(root/"missing"); } catch(const std::invalid_argument&){bad=true;}
    check(bad,"missing root");
    put(root/"empty1","");put(root/"empty2","");
    auto r=disk::scan(root);
    check(r.count==2&&r.bytes==0&&r.groups.empty(),"exclude zero-length duplicates");
    put(root/"sub"/"A.TXT","abcd");put(root/"new.txt","zbcd");
    r=disk::scan(root);
    check(r.count==4&&r.groups.empty()&&r.bytes==8&&r.types.at(0).count==2,"nested and same size, different data");
    auto uni=root/fs::u8path("中文 路径/副本.txt");put(uni,"abcd");
    put(root/"copy.dat","abcd");
    r=disk::scan(root);
    check(r.groups.size()==1 && r.groups[0].paths.size()==3 && r.extra==8,"three copies including Unicode");
    check(r.types[0].suffix==".txt" && r.types[0].bytes==12,"case-insensitive ASCII extension");
    auto sameEdges=[](char c){return std::string(70000,'X')+c+std::string(70000,'Y');};
    put(root/"x01",sameEdges('a'));put(root/"x02",sameEdges('b'));
    put(root/"x03",sameEdges('a'));put(root/"x04",sameEdges('b'));
    r=disk::scan(root,{},2);
    check(r.groups.size()==3 && r.groups[0].paths.size()==2 && r.groups[1].paths.size()==2
        &&r.extra==280010,"same 4 KiB header and tail, different middle bytes");
    check(r.largest.size()==2 && r.largest[0].bytes==140001,"top K");
    put(root/"=sum,42.txt","abc");
    std::string s=disk::csv(disk::scan(root));
    check(s.find("\xEF\xBB\xBF")==0&&s.find("副本.txt")!=std::string::npos&&s.find("\"'=sum,42.txt\"")!=std::string::npos,"BOM, CSV quoting and formula prefix");
    r=disk::scan(root,[](bool,disk::Size n){return n<2;});
    check(r.cancelled && !r.count && r.groups.empty(),"cancel traversal, discard partial data");
    r=disk::scan(root,[](bool match,disk::Size){return !match;});
    check(r.cancelled,"cancel comparison stage");
    int calls=0;
    r=disk::scan(root,[&](bool match,disk::Size){return !match || (++calls<7);});
    check(r.cancelled,"interrupt candidate processing");
    put(root/"fileA",std::string(8192,'v')); put(root/"fileB",std::string(8192,'v'));
    r=disk::scan(root);
    check(r.groups.size()==4 && r.extra==288202,"8 KiB boundary");
    bool changed=false;
    r=disk::scan(root,[&](bool match,disk::Size){
        if(match&&!changed){changed=true;put(root/"fileA","replaced");}return true;
    });
    check(!r.skipped.empty() && r.groups.size()==3,"detect size change during scan");
    std::error_code ec;
    fs::create_directory_symlink(root,root/"loop",ec);
    if(!ec) check(!disk::scan(root).skipped.empty(),"skip directory links");
    else std::cout<<"SKIP symlink (system restriction)\n";
    fs::create_hard_link(root/"fileB",root/"linked",ec);
    if(!ec) check(disk::scan(root).groups.size()==3,"exclude hard links from duplicates");
    else std::cout<<"SKIP hard link (system restriction)\n";
    r=disk::scan("sample");
    std::cout<<"Sample: "<<r.count<<" files, "<<r.bytes<<" bytes, "<<r.groups.size()<<" groups, "<<r.extra<<" redundant bytes.\n";
    check(r.count==12&&r.groups.size()==2&&r.groups[0].paths.size()==3&&r.groups[1].paths.size()==2&&r.skipped.empty(),"bundled dataset");
    check(r.largest.size()==12&&r.largest[0].bytes==140400&&r.groups[0].bytes==fs::file_size("sample/project/session.log"),"sample ranking and largest group");
    std::cout<<checks<<" checks passed.\n"; return 0;
} catch(const std::exception& e){ std::cerr<<"FAIL "<<e.what()<<"\n";return 1; }
