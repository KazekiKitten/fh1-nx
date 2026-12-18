#pragma once

namespace rex::runtime {
class FunctionDispatcher;
}

namespace fh1nx {

// Registers orphan/indirect-only guest functions that were absent from the
// pre-generated PPCFuncMappings table (e.g. Custom Game vtable entries like
// 0x8271B268 on base disc, plus ForzaHorizon1-ReImagined orphan/indirect hints).
void RegisterOrphanFunctions(rex::runtime::FunctionDispatcher* dispatcher);

}  // namespace fh1nx
