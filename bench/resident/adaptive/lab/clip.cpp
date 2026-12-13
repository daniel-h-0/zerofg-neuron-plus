// Export strictly continuous, tightly packed RGBA8 clips for the replay tools.
// No Neuron+ code is invoked here. Only rendered colors leave the lab.
#include "core/renderer.h"
#include "platform/platform.h"
#include "rgba.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace ztb;

struct Options {
    unsigned width{}, height{};
    int pairs=16;
    double hfov=0;
    std::string scene, file;
    bool validate=false;
    ParamMap params;
};

void check(bool ok, const std::string& error) {
    if (!ok) throw std::runtime_error(error);
}

Options parse(int argc, char** argv) {
    check(argc>=4, "usage: neuron_clip HEIGHT SCENE FILE [--validate] [--pairs=N] [--hfov=DEGREES] [key=value ...]");
    Options o;
    std::string h=argv[1];
    check(h=="720" || h=="1080", "height must be 720 or 1080");
    o.height=h=="720"?720:1080;
    o.width=o.height*16/9;
    o.scene=argv[2];
    o.file=argv[3];
    bool count=false;
    for (int i=4; i<argc; ++i) {
        std::string arg=argv[i];
        if (arg=="--validate") {
            o.validate=true;
            continue;
        }
        auto eq=arg.find('=');
        check(eq!=std::string::npos && eq>0 && eq+1<arg.size(), "invalid option " + arg);
        auto key=arg.substr(0,eq);
        char* end=nullptr;
        double x=std::strtod(arg.c_str()+eq+1,&end);
        check(!*end && std::isfinite(x), "invalid number in " + arg);
        if (key=="--pairs") {
            check(!count && x>=1 && x<=1024 && x==int(x), "invalid or duplicate pair count");
            o.pairs=int(x);
            count=true;
        } else if (key=="--hfov") {
            check(o.hfov==0 && x>=1 && x<=179, "invalid or duplicate horizontal field of view");
            o.hfov=x;
        } else {
            check(o.params.emplace(key,x).second, "duplicate parameter " + key);
        }
    }
    return o;
}

struct Output {
    const std::string& path;
    std::FILE* f;
    explicit Output(const std::string& name) : path(name), f(std::fopen(name.c_str(),"wbx")) {
        check(f!=nullptr, "cannot create new output " + name);
    }
    Output(const Output&) = delete;
    Output& operator=(const Output&) = delete;
    void write(const std::vector<uint8_t>& v) {
        check(std::fwrite(v.data(),1,v.size(),f)==v.size(), "short write");
    }
    void finish() {
        auto fp=f;
        f=nullptr;
        if (std::fclose(fp)) {
            std::remove(path.c_str());
            throw std::runtime_error("failed to close output");
        }
    }
    ~Output() {
        if (f) {
            std::fclose(f);
            std::remove(path.c_str());
        }
    }
};

struct Lab {
    Context ctx{};
    Renderer renderer;
    bool open=false, initialized=false;
    void begin(const Options& o) {
        std::string error;
        auto entry=platform::OpenVulkanLoader("",&error);
        check(entry!=nullptr,error);
        ContextOptions settings;
        settings.validate=o.validate;
        open=CreateContext(entry,settings,&ctx,&error);
        check(open,error);
        check(!o.validate || ctx.validation_enabled,"validation requested but unavailable");
        initialized=renderer.Init(&ctx,o.width,o.height,&error);
        check(initialized,error);
    }
    void close() {
        if (initialized) renderer.Shutdown();
        if (open) DestroyContext(&ctx);
        initialized=open=false;
    }
    ~Lab() { close(); }
};

void run(const Options& o) {
    SceneDesc scene;
    std::string problem;
    bool ok=BuildScene(o.scene,o.params,o.width,o.height,&scene,&problem);
    check(ok,problem);
    check(scene.span==1 && !scene.cut,"use unit span and cut_at for continuous clips");
    if (o.hfov) {
        // Override the pinhole projection only. Preserve the physical
        // camera path from BuildScene so angles and positions still agree
        // between exports of a scene at different focal lengths.
        const double rad=o.hfov*(std::acos(-1.0)/180);
        scene.camera.focal_px=float((0.5*o.width)/std::tan(0.5*rad));
    }
    const int pixels=int(o.width*o.height);
    std::vector<uint32_t> last(pixels);
    std::vector<uint8_t> rgba(pixels*4);
    Output out(o.file);
    Lab lab;
    lab.begin(o);
    for (int k=0; k<o.pairs; ++k) {
        TripletView v;
        check(lab.renderer.RenderTriplet(scene,k,&v), "renderer failed");
        check(v.width==o.width && v.height==o.height &&
              v.slot[0].color && v.slot[1].color && v.slot[2].color,"incomplete triplet");
        if (k) check(std::memcmp(last.data(),v.slot[0].color,pixels*4)==0,
                     "adjacent pairs disagree at the shared endpoint " + std::to_string(k));
        for (int i=k?1:0; i<3; ++i) {
            neuron_lab::unpack(pixels,v.slot[i].color,rgba.data());
            out.write(rgba);
        }
        std::memcpy(last.data(),v.slot[2].color,pixels*4);
    }
    lab.close();
    if (o.validate) {
        std::fprintf(stderr,"validation errors=%u warnings=%u\n",
                     lab.ctx.validation_errors, lab.ctx.validation_warnings);
        check(!lab.ctx.validation_errors, "validation failed");
    }
    out.finish();
    std::fprintf(stderr,"%s %ux%u, %d RGBA8 frames\n",o.scene.c_str(),o.width,o.height,1+2*o.pairs);
}
} // namespace

int main(int argc,char** argv) {
    try {
        run(parse(argc,argv));
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr,"neuron_clip: %s\n",e.what());
        return 1;
    }
}
