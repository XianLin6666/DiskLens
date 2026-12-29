#include "scanner.hpp"
#include <algorithm>
#include <array>
#include <fstream>
#include <iomanip>
#include <locale>
#include <map>
#include <sstream>
#include <stdexcept>
#include <unordered_map>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace disk {
namespace {
using Index = std::size_t;
constexpr Index block = 4096;
struct Stop {};
struct ReadError { fs::path path; };
bool skipLink(const fs::path& p, const fs::file_status& s) {
    if (fs::is_symlink(s)) return true;
#ifdef _WIN32
    const DWORD attr = GetFileAttributesW(p.c_str());
    return attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
#else
    (void)p;
    return false;
#endif
}
void checkFile(const File& f) {
    std::error_code ec;
    const auto s=fs::symlink_status(f.path,ec);
    if (ec || !fs::is_regular_file(s) || skipLink(f.path,s) ||
        fs::file_size(f.path,ec)!=f.bytes || ec ||
        fs::last_write_time(f.path,ec)!=f.modified || ec)
        throw ReadError{f.path};
}
// 最多读取头尾各 4 KiB。哈希只缩小候选范围，不足以证明内容相同。
std::uint64_t sample(const File& f) {
    checkFile(f);
    std::ifstream in(f.path,std::ios::binary);
    if (!in) throw ReadError{f.path};
    std::array<char,block> buf;
    std::uint64_t hash=14695981039346656037ULL;
    auto take = [&](Size n) {
        if (!in.read(buf.data(),static_cast<std::streamsize>(n))) throw ReadError{f.path};
        for (Size i=0;i<n;++i) {
            hash ^= static_cast<unsigned char>(buf[i]);
            hash *= 1099511628211ULL;
        }
    };
    take(std::min<Size>(block,f.bytes));
    if(f.bytes>block) {
        const Size tail=std::min<Size>(block,f.bytes-block);
        in.seekg(static_cast<std::streamoff>(f.bytes-tail));
        take(tail);
    }
    return hash;
}
bool equalBytes(const File& x,const File& y,const std::function<void()>& tick) {
    checkFile(x); checkFile(y);
    std::ifstream a(x.path,std::ios::binary),b(y.path,std::ios::binary);
    std::array<char,64*1024> left,right;
    for (Size rest=x.bytes;rest;) {
        tick();
        auto n=static_cast<std::streamsize>(std::min<Size>(rest,left.size()));
        if(!a.read(left.data(),n)) throw ReadError{x.path};
        if(!b.read(right.data(),n)) throw ReadError{y.path};
        if(!std::equal(left.begin(),left.begin()+n,right.begin())) return false;
        rest-=static_cast<Size>(n);
    }
    checkFile(x); checkFile(y);
    return true;
}
std::string suffix(const fs::path& p) {
    std::string ext=p.extension().u8string();
    for (auto& ch:ext) if(ch>='A' && ch<='Z') ch=static_cast<char>(ch-'A'+'a');
    return ext.empty() ? "无扩展名" : ext;
}
std::string quotedField(std::string value) {
    if(!value.empty() && std::string("=+-@\t\r\n").find(value[0])!=std::string::npos)
        value.insert(value.begin(),'\'');
    std::string s="\"";
    for(char c:value) { if(c=='"') s+='"'; s+=c; }
    return s+"\"";
}
}
std::string volume(Size n) {
    if(n<1024) return std::to_string(n)+" B";
    const char* names[]={"B","KiB","MiB","GiB","TiB","PiB","EiB"};
    double v=static_cast<double>(n); int i=0;
    while(v>=1024 && i<6) { v/=1024; ++i; }
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out<<std::fixed<<std::setprecision(v<10 ? 2 : 1)<<v<<" "<<names[i];
    return out.str();
}

Result scan(const fs::path& root,const Continue& keepGoing,std::size_t limit) {
    if(root.empty()) throw std::invalid_argument("请选择要扫描的文件夹");
    Result r; r.root=fs::absolute(root).lexically_normal();
    std::error_code ec;
    const auto status=fs::symlink_status(r.root,ec);
    if(ec || !fs::is_directory(status) || skipLink(r.root,status))
        throw std::invalid_argument("目录不存在、不可读取或是链接，请选择普通文件夹");
    std::vector<File> files;
    std::map<std::string,TypeStat> types;
    bool matching=false;
    const auto tick=[&]() {
        if (keepGoing && !keepGoing(matching,r.count)) throw Stop{};
    };
    auto issue=[&](const fs::path& p,const char* msg){ r.skipped.push_back({p,msg}); };
    try {
        // 用显式栈遍历目录，不跟随链接；子目录访问失败不影响其他目录。
        std::vector<fs::path> stack{r.root};
        while(!stack.empty()) {
            tick();
            fs::path dir=stack.back(); stack.pop_back();
            fs::directory_iterator it(dir,ec), end;
            if(ec) {
                if(dir==r.root) throw std::runtime_error("无法打开所选目录");
                issue(dir,"无法读取子目录"); continue;
            }
            while(it!=end) {
                tick();
                const fs::path p=it->path();
                it.increment(ec);
                if(ec) { issue(dir,"目录枚举中断"); it=end; }
                const auto st=fs::symlink_status(p,ec);
                if(ec) { issue(p,"无法读取属性"); continue; }
                if(skipLink(p,st)) { issue(p,"已跳过链接或重解析点"); continue; }
                if(fs::is_directory(st)) { stack.push_back(p); continue; }
                if(!fs::is_regular_file(st)) { issue(p,"非常规文件"); continue; }
                const Size bytes=fs::file_size(p,ec);
                if(ec) { issue(p,"无法读取大小"); continue; }
                const auto modified=fs::last_write_time(p,ec);
                if(ec) { issue(p,"无法读取修改时间"); continue; }
                files.push_back({p,bytes,modified});
                ++r.count; r.bytes+=bytes;
                const auto ext=suffix(p);
                auto& t=types[ext]; t.suffix=ext; t.bytes+=bytes; ++t.count;
            }
        }
        for(auto& pair:types) r.types.push_back(std::move(pair.second));
        std::sort(r.types.begin(),r.types.end(),[](auto& a,auto& b){
            return a.bytes!=b.bytes ? a.bytes>b.bytes : a.suffix<b.suffix;
        });
        const Index k=std::min(files.size(),limit);
        std::partial_sort(files.begin(),files.begin()+k,files.end(),[](auto& a,auto& b){
            return a.bytes!=b.bytes ? a.bytes>b.bytes : a.path<b.path;
        });
        r.largest.assign(files.begin(),files.begin()+k);
        matching=true;
        tick();
        std::unordered_map<Size,std::vector<Index>> buckets;
        for(Index i=0;i<files.size();++i) if(files[i].bytes) buckets[files[i].bytes].push_back(i);
        for(auto& pair:buckets) {
            tick();
            if(pair.second.size()<2) continue;
            std::unordered_map<std::uint64_t,std::vector<Index>> hits;
            for(Index i:pair.second) {
                tick();
                const File& f=files[i];
                const auto links=fs::hard_link_count(f.path,ec);
                if(ec || links!=1) { issue(f.path,"查重跳过硬链接或链接数未知"); continue; }
                try { hits[sample(f)].push_back(i); ++r.sampled; }
                catch(const ReadError& e) { issue(e.path,"查重时文件变化或不可读"); }
            }
            // 同样本可对应多组内容。每个候选与组内代表文件逐字节比对。
            for(auto& hit:hits) {
                auto& list=hit.second;
                if(list.size()<2) continue;
                std::vector<std::vector<Index>> groups;
                for(Index i:list) {
                    tick();
                    bool placed=false;
                    for(auto& g:groups) {
                        try {
                            ++r.compared;
                            if(equalBytes(files[g.front()],files[i],tick)) {
                                g.push_back(i); placed=true; break;
                            }
                        } catch(const ReadError& e) {
                            issue(e.path,"逐字节核对时文件变化或不可读");
                            if(e.path==files[i].path) { placed=true; break; }
                        }
                    }
                    if(!placed) groups.push_back({i});
                }
                for(auto& g:groups) {
                    if(g.size()<2) continue;
                    Group group{pair.first,{}};
                    for(Index i:g) {
                        try { checkFile(files[i]); group.paths.push_back(files[i].path); }
                        catch(const ReadError& e) { issue(e.path,"文件已变化"); }
                    }
                    if(group.paths.size()<2) continue;
                    std::sort(group.paths.begin(),group.paths.end());
                    r.extra+=group.extra(); r.groups.push_back(std::move(group));
                }
            }
        }
        std::sort(r.groups.begin(),r.groups.end(),[](auto& a,auto& b){
            return a.extra()!=b.extra() ? a.extra()>b.extra() : a.paths.front()<b.paths.front();
        });
    } catch(const Stop&) { Result stopped; stopped.root=r.root; stopped.cancelled=true; return stopped; }
    return r;
}
std::string csv(const Result& r) {
    std::ostringstream out;
    out<<"\xEF\xBB\xBF"<<"类别,序号或组号,名称,字节数,绝对路径,说明\r\n";
    auto line=[&](const char* kind,Size id,const fs::path& p,Size n,const std::string& note) {
        out<<kind<<','<<id<<','<<quotedField(p.filename().u8string())<<','<<n<<','
           <<quotedField(p.u8string())<<','<<quotedField(note)<<"\r\n";
    };
    Size id=0;
    for(const auto& f:r.largest) line("大文件",++id,f.path,f.bytes,"");
    id=0;
    for(const auto& g:r.groups) {
        ++id;
        for(const auto& p:g.paths) line("重复文件",id,p,g.bytes,"同组内容相同");
    }
    for(const auto& t:r.types) out<<"文件类型,,"<<quotedField(t.suffix)<<','<<t.bytes<<",,"<<t.count<<" 个文件\r\n";
    for(const auto& s:r.skipped) line("跳过",0,s.path,0,s.reason);
    return out.str();
}
}
