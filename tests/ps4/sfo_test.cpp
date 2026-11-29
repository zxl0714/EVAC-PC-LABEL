#include "backends/ps4/content/sfo.h"

int main() {
    return kt::content::SfoSelfTest() ? 0 : 1;
}
