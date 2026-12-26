#include "fat.hpp"
#include <io/fs/browser.hpp>
#include <io/buffer.hpp>
#include <io/fs/save.hpp>
#include <timing/software_clock.hpp>
using namespace io;
using namespace io::fs;
using timing::SoftwareClock;
using Cache16 = StaticFileBrowser<16, 1024>;
using Save128 = StaticSafeSave<128>;
using Reader512 = StaticBufferedReader<512>;
using Writer512 = StaticBufferedWriter<512>;
#define MEASURE(T) char g_##T[sizeof(T)]
MEASURE(MemoryStream);
MEASURE(BufferedReader);
MEASURE(BufferedWriter);
MEASURE(Path);
MEASURE(FileBrowser);
MEASURE(BrowserEntry);
MEASURE(SafeSave);
MEASURE(FatFile);
MEASURE(FatDirectory);
MEASURE(FileInfo);
MEASURE(DirEntry);
MEASURE(SoftwareClock);
MEASURE(Cache16);
MEASURE(Save128);
MEASURE(Reader512);
MEASURE(Writer512);
