#include "model.h"
#include "numeric_arg.h"
#include <iostream>
#include <sstream>
#include <stdexcept>
int wmain(int argc,wchar_t** argv){
    using namespace model;
    try {
        if(argc<3)throw std::runtime_error("tw-glb inspect FILE | repair --out DIR FILE... | look OUT.png MODEL[,MODEL] CLIP:FRACTION... [--dir=DIR] [--view=YAW,PITCH]");
        std::wstring cmd=argv[1];if(cmd==L"inspect"){for(int i=2;i<argc;++i)inspect(Glb(argv[i]));}
        else if(cmd==L"repair"){
            fs::path out;std::vector<fs::path> files;
            for(int i=2;i<argc;++i){if(std::wstring(argv[i])==L"--out"&&i+1<argc)out=argv[++i];else files.emplace_back(argv[i]);}
            if(out.empty()||files.empty())throw std::runtime_error("repair needs input files and --out DIR");
            for(const auto& f:files){Glb g(f);repair(g,out);}
        } else if(cmd==L"look"){
            if(argc<5)throw std::runtime_error("Expected output, model names and pose specs");
            fs::path out=argv[2],dir="glb_in";std::vector<std::string> names,poses;View v;
            std::stringstream list(fs::path(argv[3]).string());for(std::string n;std::getline(list,n,',');)names.push_back(n);
            for(int i=4;i<argc;++i){std::wstring arg=argv[i];if(arg.starts_with(L"--dir="))dir=arg.substr(6);
                else if(arg.starts_with(L"--view=")){
                    const auto [yaw,pitch]=finitePair(fs::path(arg.substr(7)).string(),"--view");
                    v={std::remainder(yaw,360.),std::remainder(pitch,360.)};
                }
                else poses.push_back(fs::path(argv[i]).string());}
            if(names.empty()||poses.empty())throw std::runtime_error("No model or poses");
            preview(out,dir,names,poses,v);
        }else throw std::runtime_error("Unknown command");
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
