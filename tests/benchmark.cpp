// 仅操作新建的临时目录。8000 份不同内容，另有 2000 份副本。
#include "scanner.hpp"
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
namespace fs=std::filesystem;
using Clock=std::chrono::steady_clock;
struct Folder {
    fs::path path=fs::temp_directory_path()/("disklens-benchmark-"+std::to_string(Clock::now().time_since_epoch().count()));
    Folder(){ if(!fs::create_directory(path)) throw std::runtime_error("temp unavailable"); }
    ~Folder(){std::error_code ec;fs::remove_all(path,ec);}
};
int main() try {
    Folder temp;
    std::cout<<"Creating 10,000 temporary 4096-byte files...\n"<<std::flush;
    for(int i=0;i<10000;++i){
        auto sub=temp.path/std::to_string(i/100);
        if(i%100==0)fs::create_directory(sub);
        std::string data="DiskLens fixture "+std::to_string(i%8000)+"\n";
        data.resize(4096,'.');
        std::ofstream f(sub/(std::to_string(i)+".txt"),std::ios::binary);
        f<<data;f.close();if(!f)throw std::runtime_error("fixture write failed");
    }
    for(int i=1;i<=3;i++){
        auto start=Clock::now();
        auto r=disk::scan(temp.path);
        auto elapsed=std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-start).count();
        std::cout<<"Run "<<i<<": files="<<r.count<<" groups="<<r.groups.size()
            <<" redundant_bytes="<<r.extra<<" skipped="<<r.skipped.size()
            <<" compared="<<r.compared<<" elapsed_ms="<<elapsed<<"\n";
        if(r.count!=10000 || r.groups.size()!=2000 || r.extra!=8192000 || !r.skipped.empty() ||
             r.largest.size()!=100 || r.bytes!=40960000) throw std::runtime_error("unexpected results");
    }
    std::cout<<"PASS. Times exclude creation and cleanup. File system cache may be warm.\n";
} catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
