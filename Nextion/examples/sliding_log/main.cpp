#include "check.hpp"
// Compile the same example against the production application as well.
template nex::Error example::SlidingLog<>::tick(nex::Application<> &, uint32_t);
int main() { return example::checkLog() ? 0 : 1; }
