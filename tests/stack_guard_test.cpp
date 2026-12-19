#include "lucy/stack_guard.hpp"

int main() {
    // A zero boundary silently disables native stack protection. This must be
    // discoverable on every supported OS, including older Windows SDKs.
    return lucy::stack_floor() == 0 ? 1 : 0;
}
