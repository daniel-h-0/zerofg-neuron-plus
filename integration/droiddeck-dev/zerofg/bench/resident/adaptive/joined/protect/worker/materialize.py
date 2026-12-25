"""Materialize the experimental TU in a new build folder. Never edit the resident sources."""
import hashlib
from pathlib import Path
import sys

HERE=Path(__file__).resolve().parent
RESIDENT=HERE.parents[3]
SOURCE="891d788223094d09d32797f4928027856af0871b"


def source():
    raw=(RESIDENT/"worker.cpp").read_bytes().replace(b"\r\n",b"\n")
    if hashlib.sha1(b"blob "+str(len(raw)).encode()+b"\0"+raw,usedforsecurity=False).hexdigest()!=SOURCE:
        raise ValueError("review worker.cpp changes before producing a new A/B")
    return raw.decode("utf8")


def overlay(original):
    def edit(before,after):
        nonlocal original
        if original.count(before)!=1:
            raise ValueError("expected a unique worker insertion at "+before[:60])
        original=original.replace(before,after)
    edit('#include "adaptive/remaining.h"', '''#include "adaptive/remaining.h"
#include "transaction.h"
static_assert(zr::W==five::width && zr::H==five::height);''')
    edit("    adaptive::CameraSequence sequence;", """    adaptive::CameraSequence sequence;
    protect::Context* guard;""")
    edit("    if(s->pool.n) tf_pool_destroy(&s->pool);", """    if(s->pool.n) tf_pool_destroy(&s->pool);
    protect::destroy(s->guard);""")
    edit("uint32_t schedule=0,bool leading=false,unsigned elapsed=0) {",
         """uint32_t schedule=0,bool leading=false,unsigned elapsed=0,
                    protect::Ticket* ticket=nullptr) {
    if(s && !ticket)protect::forget(s->guard);""")
    edit("        stamps[10]=int(job.cut);\n        mark(4);", """        // Use the original attached planes, never the temporary VTCM band.
        if(ticket && (rc=ticket->draw(s->guard,s->pool,mode,schedule,indices,count,
                                      job.cut,a,b,dst,s->state.g)))return rc;
        stamps[10]=int(job.cut);
        mark(4);""")
    edit("    if(!s || !s->pair_cache)return generate(s,slot,mode,ni-2,indices,stamps,n,schedule);",
         """    protect::Ticket ticket(s?s->guard:nullptr,slot);
    auto execute=[&](){return generate(s,slot,mode,ni-2,indices,stamps,n,schedule,false,0,&ticket);};
    if(!s || !s->pair_cache)return ticket.finish(execute());""")
    edit("    rc=generate(s,slot,mode,ni-2,indices,stamps,n,schedule);","    rc=execute();")
    edit("    return rc?rc:status;", "    return ticket.finish(rc?rc:status);")
    return original


if __name__=="__main__":
    output=Path(sys.argv[1]).resolve()
    if output.is_relative_to(RESIDENT):
        raise ValueError("build outside resident/")
    with output.open("x",encoding="utf8",newline="\n") as f:
        f.write(overlay(source()))
