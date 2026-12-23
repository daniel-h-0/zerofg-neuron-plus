#include "stroke.h"
#ifdef _WIN32
#define PUBLIC __declspec(dllexport)
#else
#define PUBLIC __attribute__((visibility("default")))
#endif
extern "C" PUBLIC void strokes(const uint8_t* a,const uint8_t* b,const uint8_t* m,
                               uint8_t* prior,uint8_t* flags,int w,int h){
    stroke::select(a,b,m,prior,flags,w,h);
}
