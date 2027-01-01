// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

namespace k1 {
// Local boot checkpoints for Device Portal. Keep two small runs. Never
// record game text, paths, player names, raw exceptions or save contents.
class RuntimeLog {
    std::filesystem::path destination;
    std::chrono::steady_clock::time_point start;
    unsigned lines=0;
public:
    void begin(const std::filesystem::path& local, unsigned major,unsigned minor,
               unsigned build,unsigned revision) noexcept {
        try {
            destination.clear();
            auto output=local/"K1Startup.txt";
            std::error_code error;
            if(std::filesystem::is_regular_file(output,error)){
                auto previous=local/"K1Previous.txt";
                std::filesystem::copy_file(output,previous,
                    std::filesystem::copy_options::overwrite_existing,error);
                if(error)return;
            }
            std::ofstream file(output,std::ios::trunc);
            file<<"K1 Native x64 "<<major<<'.'<<minor<<'.'<<build<<'.'<<revision<<'\n';
            file.close();
            if(file){
                destination=output;
                lines=0;
                start=std::chrono::steady_clock::now();
            }
        }catch(...){}
    }
    void mark(const char* milestone,long long code=0) noexcept {
        if(destination.empty()||lines>=1024)return;
        try{
            ++lines;
            auto elapsed=std::chrono::steady_clock::now()-start;
            std::ofstream file(destination,std::ios::app);
            file<<std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count()<<" ms   "<<milestone;
            if(code)file<<"   "<<code;
            file<<'\n';
        }catch(...){}
    }
};
}
