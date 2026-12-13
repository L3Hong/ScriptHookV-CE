#include "Engine/BoundedMemoryQuery.h"
#include "Engine/WindowsImageSnapshot.h"
#include "Runtime/Enhanced1158Runtime.h"
#include "Runtime/HandlerValidationCache.h"
#include <iostream>
#include <vector>
#include <chrono>
#include <stdexcept>
#include <cstring>
namespace en = scripthookv_ce::runtime::enhanced1158;
namespace rt = scripthookv_ce::runtime;
using Query = scripthookv_ce::game::BoundedMemoryQuery;
void Check(bool v, const char *m) { if (!v) throw std::runtime_error(m); }
template<class Function> void Measure(const char *name, Function function, bool benchmark) {
    std::vector<double> values;
    for (unsigned i = 0; i < (benchmark ? 103u : 3u); ++i) {
        const auto start = std::chrono::steady_clock::now();
        Check(function(), "Validation benchmark rejected");
        const auto us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now()-start).count();
        if (i >= 2) values.push_back(us);
    }
    std::sort(values.begin(), values.end());
    std::cout << "{\"stage\":\"" << name << "\",\"samples\":" << values.size() << ",\"calls_per_sample\":1"
              << ",\"median_us_per_call\":" << values[values.size()/2]
              << ",\"p95_us_per_call\":" << values[(values.size()-1)*95/100]
              << ",\"p99_us_per_call\":" << values[(values.size()-1)*99/100] << "}\n";
}
int main(int argc, char **argv) {
    HANDLE file=INVALID_HANDLE_VALUE, mapping{}; void *view{};
    try {
        const bool benchmark = argc > 1;
        auto image = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
        auto handler = reinterpret_cast<std::uintptr_t>(&main);
        if (argc > 2) {
            file=CreateFileA(argv[2],GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
            Check(file!=INVALID_HANDLE_VALUE,"Open archived exact-build executable for read-only image mapping");
            mapping=CreateFileMappingW(file,nullptr,PAGE_READONLY|SEC_IMAGE,0,0,nullptr);
            Check(mapping!=nullptr,"Create read-only PE image mapping");
            view=MapViewOfFile(mapping,FILE_MAP_READ,0,0,0); Check(view!=nullptr,"Map PE image without loading/executing it");
            image=reinterpret_cast<std::uintptr_t>(view); handler=image+en::profile::Wait;
            // Warm resident .text pages as in gameplay; NO image code executes.
            const auto *dos=static_cast<const IMAGE_DOS_HEADER *>(view);
            const auto *nt=reinterpret_cast<const IMAGE_NT_HEADERS64 *>(image+dos->e_lfanew);
            auto *section=IMAGE_FIRST_SECTION(nt);
            std::array<unsigned char,4096> scratch{};
            for(unsigned i=0;i<nt->FileHeader.NumberOfSections;++i)
                if(section[i].Characteristics & IMAGE_SCN_MEM_EXECUTE)
                    for(std::size_t at=0;at<section[i].Misc.VirtualSize;at+=4096) {
                        SIZE_T copied{};
                        const auto count=(std::min)(scratch.size(),std::size_t(section[i].Misc.VirtualSize)-at);
                        Check(ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void *>(image+section[i].VirtualAddress+at),scratch.data(),count,&copied)&&copied==count,"Warm captured executable code pages");
                    }
        }
        const auto probe=[&](std::uintptr_t address,unsigned char &byte) noexcept {
            return scripthookv_ce::game::LocalRead(nullptr,address,&byte,1);
        };
        auto page=[&](bool bounded) noexcept {
            Query::Page p{};
            if(bounded) { if(!Query::One(handler,p))return false; }
            else { MEMORY_BASIC_INFORMATION v{}; if(!VirtualQuery(reinterpret_cast<void *>(handler),&v,sizeof v)||v.State!=MEM_COMMIT)return false;
                p={reinterpret_cast<std::uintptr_t>(v.AllocationBase),0,v.Type,v.Protect}; }
            const auto f=p.protection&255;
            return p.allocation==image&&p.type==MEM_IMAGE&&!(p.protection&(PAGE_NOACCESS|PAGE_GUARD))&&
                (f==PAGE_EXECUTE||f==PAGE_EXECUTE_READ||f==PAGE_EXECUTE_READWRITE||f==PAGE_EXECUTE_WRITECOPY);
        };
        Measure("before_handler_page_and_byte",[&]{unsigned char b{};return page(false)&&probe(handler,b);},benchmark);
        rt::HandlerValidationCache<> cache;
        rt::HandlerValidationToken token{image,image,1,1,1};
        Measure("after_handler_cold",[&]{++token.turn;return page(true)&&cache.Check(token,handler,
            [](std::uintptr_t){return rt::HandlerPageValidation{true,true};},probe).allowed;},benchmark);
        Measure("after_handler_warm",[&]{return page(true)&&cache.Check(token,handler,
            [](std::uintptr_t){return rt::HandlerPageValidation{true,true};},probe).allowed;},benchmark);
        alignas(8) std::array<unsigned char,0xd8+176*8> table{};
        alignas(8) std::array<unsigned char,0x80> program{};
        const auto base=reinterpret_cast<std::uintptr_t>(table.data())-en::profile::ProgramTable;
        const auto selected=reinterpret_cast<std::uintptr_t>(program.data());
        table[1+(en::profile::PersistentHash&31)]=3;
        std::memcpy(table.data()+0xd8+3*8,&selected,8);
        const auto hash=en::profile::PersistentHash;
        std::memcpy(program.data()+0x58,&hash,4);
        en::Reader reader{scripthookv_ce::game::LocalRead,nullptr};
        en::ProgramBinding witness;
        Measure("before_program_lookup",[&]{return en::Program(reader,base)==selected;},benchmark);
        Measure("after_program_witness_cold",[&]{return witness.Capture(reader,base,selected);},benchmark);
        Measure("after_program_witness_warm",[&]{return witness.Current(reader,base,selected);},benchmark);
        if(view)UnmapViewOfFile(view);if(mapping)CloseHandle(mapping);if(file!=INVALID_HANDLE_VALUE)CloseHandle(file);
        return 0;
    } catch(const std::exception &e) {
        if(view)UnmapViewOfFile(view);if(mapping)CloseHandle(mapping);if(file!=INVALID_HANDLE_VALUE)CloseHandle(file);
        std::cerr<<e.what()<<'\n';return 1;
    }
}
