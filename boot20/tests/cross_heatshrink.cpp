#include <boot/heatshrink_update.hpp>
template class boot::HeatshrinkUpdate<HS_BITS>;
unsigned char measured_size[sizeof(boot::HeatshrinkUpdate<HS_BITS>)];
