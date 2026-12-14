// SPDX-License-Identifier: GPL-3.0-or-later
#include "../iap-mux.h"
#include <cassert>

static QByteArray hex(const char* value) { return QByteArray::fromHex(value); }
static void packet(IapMux& mux, int cid, const char* data) {
    auto body = hex(data);
    mux.receive(QByteArray(1, char(body.size())) + char(0) + char(cid) + char(0) + body);
}
int main() {
    IapMux mux;
    mux.start();
    assert(mux.events == hex("0201200c0008000100024b040001004500"));
    mux.data("abcdef");
    packet(mux, 1, "034b080050004500000000000401040045000000054c0600450000000000");
    assert(mux.events.contains(hex("060001001b35111c00000000decafadedecadeafdecacafe")));
    IapMux invalid = mux;
    packet(invalid, 69, "070001000a00073505190003081f00");
    assert(invalid.closed());
    packet(mux, 69, "070001000a00073505190003080200");
    assert(mux.events.endsWith(hex("0241040003004400")));
    packet(mux, 1, "0341080051004400000000000542060044000000000004020800440000000102f700");
    assert(mux.events.endsWith(hex("033f011c")));
    packet(mux, 68, "037301d7");
    assert(mux.events.endsWith(hex("03ef15831104f007007f00000770")));
    packet(mux, 68, "03ef15811104e007000300000170");
    assert(mux.events.endsWith(hex("133f0196")));
    packet(mux, 68, "1373015d");
    assert(mux.ready() && mux.events.endsWith(hex("13ef0761626365")));
    assert(!mux.events.contains("def"));
    packet(mux, 68, "11ff0101a3");
    assert(mux.events.endsWith(hex("13ef0764656665")));
    packet(mux, 68, "11ef0761626300");
    assert(mux.output.isEmpty());
    for (int i = 0; i < 5; ++i) packet(mux, 68, "11ef07616263bf");
    assert(mux.output == QByteArray("abc").repeated(5));
    assert(mux.events.endsWith(hex("13ff010579")));
    packet(mux, 68, "0153019c");
    assert(mux.closed());
    IapMux overflow;
    overflow.data(QByteArray(32769, 'a'));
    assert(overflow.closed());
}
