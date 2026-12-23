// Native validation bridge for one opt-in instance. No production dispatch changes.
#include "five.h"
#include <new>
#include <cstddef>
#ifdef _WIN32
#define PUBLIC __declspec(dllexport)
#else
#define PUBLIC __attribute__((visibility("default")))
#endif

extern "C" PUBLIC std::size_t state_size(){return sizeof(five::State);}
extern "C" PUBLIC void begin_history(void* p){
    new(p) five::State{};
}
extern "C" PUBLIC int midpoint(void* p,const uint8_t* a,const uint8_t* b,uint8_t* m,
                                uint64_t first,int reset){
    five::Scratch scratch;
    return five::apply(*static_cast<five::State*>(p),scratch,a,b,m,first,reset!=0);
}
