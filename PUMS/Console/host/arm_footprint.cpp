// Compile to an object only. The arrays encode sizeof as symbol sizes for nm.
// Do not link the measurement arrays into a firmware image.
#include "mock_transport.hpp"
#include "smcp/new_smcp/node.hpp"

using namespace smcp::proto;
using Wire = comm::MockTransport<3>;
using Stack = Node<Wire, 4, 4>;
using Message = Stack::Message;
using Larger = Node<Wire, 8, 8>;

#define SIZE(name, type) char name[sizeof(type)]
SIZE(channel, comm::TxChannel);
SIZE(scheduler, comm::TxScheduler);
SIZE(iproto, comm::IProto<Stack::Base>);
SIZE(mock, Wire);
SIZE(mock1, comm::MockTransport<1>);
SIZE(node, Stack);
SIZE(node8, Larger);
SIZE(arpObject, Stack::Arp);
SIZE(resolve, arp::Resolve);
SIZE(baseObject, Stack::Base);
SIZE(heartbeat, Stack::Heart);
SIZE(ncpObject, Stack::Ncp);
SIZE(faultObject, Stack::Fault);
SIZE(message, Message);
SIZE(message8, Larger::Message);
SIZE(job, Message::Send);
SIZE(token, comm::TxToken);
SIZE(connection, hb::Connection);
#ifdef MEASURE_PRIVATE_LAYOUT
SIZE(dialog, Message::Dialog);
SIZE(tx, Message::Transmit);
SIZE(rx, Message::Receive);
#endif

void exercise(Wire& wire, const Name& name, arp::IArpListener& arpListener,
              hb::IHbListener& hbListener, msg::Receiver& receiver, fault::Listener& errors,
              const uint8_t* data)
{
    Stack node(wire, name, arpListener, hbListener, 100, &errors, &receiver);
    Message::Send job;
    node.ncp.assign(1);
    for (unsigned i = 0; i < 100; ++i) {
        node.tick(i);
        wire.completeAll(true);
    }
    const auto txn = node.message.open(2);
    if (txn && node.message.sendBlock(job, {2, txn}, data, 36)) node.tick(100);
    node.stop();
    (void)wire.close();
    node.tick(101);
}
