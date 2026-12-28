// Integration function only. Compiling this file never initiates a transfer.
#include "nex/reader20.hpp"
#include "nex/service.hpp"

using namespace nex;

// Call from the worker on a dedicated silent page. The caller owns the large
// objects and the image stream, including during a baud change.
Error uploadImage(Application<ServiceConfig> &app, Transfer &transfer,
                  nex::TftUpload &image, serial::IPort &panelPort,
                  PageId quietPage, const char *model, uint32_t bytes,
                  uint32_t transferBaud) {
  if (!app.pagePrepared(quietPage))
    return Error::Unsafe;
  auto options = uploadOptions(panelPort, model, transferBaud);
  return app.serviceOnPage(transfer, Transfer::upload(image, bytes, options),
                           quietPage);
}
