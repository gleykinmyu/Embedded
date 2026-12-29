"""Modbus RTU via the WB port/Load MQTT RPC. Use an isolated trusted control network."""
import json
import queue
import struct
import uuid

def crc(data):
    value=65535
    for b in data:
        value^=b
        for _ in range(8):
            value=(value>>1)^(0xa001 if value&1 else 0)
    return value.to_bytes(2,"little")

class Wire:
    def __init__(self,host,bind="",port="/dev/ttyRS485-2",address=17,*,frame_timeout=20):
        self.frame_timeout=frame_timeout
        import paho.mqtt.client as mqtt
        self.address=address
        self.path=port
        self.client=mqtt.Client(mqtt.CallbackAPIVersion.VERSION2)
        self.topic="/rpc/v1/wb-mqtt-serial/port/Load/"+uuid.uuid4().hex
        self.inbox=queue.Queue()
        self.client.on_message=lambda c,u,msg:self.inbox.put(msg.payload)
        self.client.connect(host,1883,bind_address=bind)
        self.client.subscribe(self.topic+"/reply")
        self.client.loop_start()
        self.id=0
    def close(self):
        self.client.disconnect()
        self.client.loop_stop()
    def exchange(self,pdu,size):
        data=bytes([self.address])+pdu
        self.id+=1
        params=dict(path=self.path,baud_rate=115200,parity="N",data_bits=8,stop_bits=2,
                    response_timeout=750,frame_timeout=self.frame_timeout,total_timeout=2500,
                    msg=(data+crc(data)).hex(),format="HEX",response_size=size)
        self.client.publish(self.topic,json.dumps(dict(id=self.id,params=params)))
        while True:
            try:
                reply=json.loads(self.inbox.get(timeout=4))
            except queue.Empty:
                raise TimeoutError("WB RPC timeout") from None
            if reply["id"]==self.id:break
        if reply.get("error"):raise IOError(str(reply["error"]))
        raw=bytes.fromhex(reply["result"]["response"])
        if len(raw)!=size or raw[:2]!=data[:2] or crc(raw[:-2])!=raw[-2:]:
            raise IOError("Unexpected response "+raw.hex())
        return raw[2:-2]
    def read(self,reg,count):
        data=self.exchange(struct.pack(">BHH",4,reg,count),5+2*count)
        if data[0]!=2*count:raise IOError("Unexpected byte count")
        return data[1:]
    def write(self,reg,words):
        prefix=struct.pack(">BHH",16,reg,len(words))
        reply=self.exchange(prefix+struct.pack(">B"+"H"*len(words),2*len(words),*words),8)
        if reply!=prefix[1:]:raise IOError("Write failed")
