#include "experiments/canary/build_types/hello_source_set.h"
#include "experiments/canary/build_types/hello_static.h"
#include <print>

int main() {
    std::println("build-type demo (this executable is the link tool's output)");
    std::println("  cc/cxx: {}", SourceSetGreeting());
    std::println("  alink:  {}", StaticGreeting());
    std::println("  solink/solink_module produced libhello_shared and libhello_module "
                 "alongside this binary; inspect them with nm.");
    return 0;
}
