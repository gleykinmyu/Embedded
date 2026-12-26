#pragma once
#include "../core/nexTransferProtocol.hpp"
#include "service.hpp"
namespace nex::v1 {
// One caller owns sys2 and the panel filesystem for the whole sequence.
template <class App> class Files {
  App &app;
  uint8_t page;
  static View directory(View path, Wire &storage) {
    if (!path.empty() && path.back() == '/')
      path.remove_suffix(1);
    if (!valid(path))
      return {};
    return storage.add(path).add("/").view();
  }
  static bool valid(View path) {
    if (path.substr(0, 4) != "ram/" && path.substr(0, 4) != "sd0/")
      return false;
    path.remove_prefix(4);
    for (;;) {
      auto slash = path.find('/');
      auto part = path.substr(0, slash);
      if (part.empty() || part == "." || part == "..")
        return false;
      for (unsigned char c : part)
        if (c < 32 || c == Physical::TERM_BYTE || c == '"' || c == '\\' ||
            c == '*' || c == '?' || c == ':')
          return false;
      if (slash == View::npos)
        return true;
      path.remove_prefix(slash + 1);
    }
  }
  Error one(View verb, View path) {
    return valid(path)
               ? app.command(Wire{}.instruction(verb).quoted(path).view(), page)
               : Error::Invalid;
  }
  Error two(View verb, View from, View to) {
    if (!valid(from) || !valid(to) || from.substr(0, 4) != to.substr(0, 4))
      return Error::Invalid;
    return app.command(
        Wire{}.instruction(verb).quoted(from).add(",").quoted(to).view(), page);
  }
  Error dirCommand(View verb, View path) {
    Wire storage;
    auto dir = directory(path, storage);
    if (dir.empty())
      return Error::Invalid;
    return app.command(Wire{}.instruction(verb).quoted(dir).view(), page);
  }
  static constexpr auto &resultRegister = nis::var::sys2;
  static constexpr int pendingResult = 2; // Only 0 and 1 are valid replies.
  Result<bool> find(View verb, View path, bool dir = false) {
    Wire storage;
    if (dir)
      path = directory(path, storage);
    if (dir ? path.empty() : !valid(path))
      return {};
    Wire w;
    w.instruction(verb).quoted(path).add(",").add(resultRegister);
    if (!w.valid)
      return {};
    auto errors = app.statistics().errors;
    auto e = app.command(
        Wire{}.add(resultRegister).add("=").number(pendingResult).view(), page);
    if (e == Error::Ok)
      e = app.command(w.view(), page);
    if (e != Error::Ok)
      return {false, e};
    auto r = app.get(Descriptor<int32_t>{{resultRegister, nullptr, page}});
    if (!r)
      return {false, r.error};
    if (app.statistics().errors != errors || unsigned(r.value) > 1)
      return {false, Error::Panel};
    return {r.value == 1, Error::Ok};
  }
  template <size_t N>
  Error transfer(Transfer &t, View path, uint8_t (&data)[N], bool writing,
                 uint32_t offset, uint32_t count, FileCrc crc) {
    if (!valid(path) || page == Global || !validCrc(crc) ||
        (count && offset > UINT32_MAX - (count - 1)))
      return Error::Invalid;
    String<TxFrame::MAX_PAYLOAD + 1> name;
    if (!name.assign(Wire{}.quoted(path).view()) || !name.data[0])
      return Error::Invalid;
    auto request =
        writing ? Transfer::writeFile(name.data, data, count)
                : Transfer::readFile(name.data, data, offset, count, crc);
    return app.serviceOnPage(t, request, page);
  }

public:
  Files(App &owner, PageId quietPage) : app(owner), page(quietPage) {}
  Error create(View path, uint32_t bytes) {
    return valid(path) ? app.command(Wire{}
                                         .instruction(nis::verb::newfile)
                                         .quoted(path)
                                         .add(",")
                                         .number(bytes)
                                         .view(),
                                     page)
                       : Error::Invalid;
  }
  Error remove(View path) { return one(nis::verb::delfile, path); }
  Error rename(View from, View to) { return two(nis::verb::refile, from, to); }
  Result<bool> exists(View path) { return find(nis::verb::findfile, path); }
  Error createDir(View path) { return dirCommand(nis::verb::newdir, path); }
  Error removeDir(View path) { return dirCommand(nis::verb::deldir, path); }
  Error renameDir(View from, View to) {
    Wire a, b;
    auto src = directory(from, a), dst = directory(to, b);
    if (src.empty() || dst.empty() || src.substr(0, 4) != dst.substr(0, 4))
      return Error::Invalid;
    return app.command(Wire{}
                           .instruction(nis::verb::redir)
                           .quoted(src)
                           .add(",")
                           .quoted(dst)
                           .view(),
                       page);
  }
  Result<bool> dirExists(View path) {
    return find(nis::verb::finddir, path, true);
  }
  template <size_t N>
  Error read(Transfer &t, View path, uint8_t (&data)[N], uint32_t offset = 0,
             uint32_t count = N, FileCrc crc = FileCrc::None) {
    return transfer(t, path, data, false, offset, count, crc);
  }
  template <size_t N>
  Error read(Transfer &t, View path, uint8_t (&data)[N], uint32_t offset,
             uint32_t count, unsigned crc) {
    return crc <= 255 ? read(t, path, data, offset, count, FileCrc(crc))
                      : Error::Invalid;
  }
  template <size_t N>
  Error write(Transfer &t, View path, uint8_t (&data)[N], uint32_t count = N) {
    return transfer(t, path, data, true, 0, count, FileCrc::None);
  }
  Result<uint32_t> size(Transfer &t, View path) {
    uint8_t bytes[4]{};
    auto e = read(t, path, bytes, 0, 0);
    return {uint32_t(bytes[0]) | (uint32_t(bytes[1]) << 8) |
                (uint32_t(bytes[2]) << 16) | (uint32_t(bytes[3]) << 24),
            e};
  }
};
} // namespace nex::v1
