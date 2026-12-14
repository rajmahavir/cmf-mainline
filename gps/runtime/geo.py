#!/usr/bin/python3
"""Local gpsd NMEA client for GeoClue. No position cache or network provider."""
import asyncio, os, re, socket
from functools import reduce
from operator import xor

clients=set()
async def connected(reader,writer):
    clients.add(writer)
    try:
        while await reader.read(256):
            pass
    finally:
        clients.discard(writer)
        writer.close()

def gp(line):
    m=re.fullmatch(rb'\$G[NP](GGA|RMC)(,[^*\r\n]+)\*([\da-fA-F]{2})',line.strip())
    if not m or reduce(xor,line.strip()[1:-3],0)!=int(m[3],16):
        return
    fields=m[2].split(b',')
    if m[1]==b'GGA' and (len(fields)<10 or fields[6] not in (b'1',b'2',b'4',b'5')):
        return
    if m[1]==b'RMC' and (len(fields)<10 or fields[2]!=b'A'):
        return
    body=b'GP'+m[1]+m[2]
    return b'$'+body+b'*%02X\r\n'%reduce(xor,body,0)

async def main():
    path='/run/cmf-geo/gps.sock'
    server=await asyncio.start_unix_server(connected,path)
    os.chmod(path,0o660)
    async with server:
        while True:
            writer=None
            try:
                reader,writer=await asyncio.open_connection('127.0.0.1',2947)
                writer.write(b'?WATCH={"enable":true,"json":false,"nmea":true};\n')
                await writer.drain()
                while True:
                    line=await asyncio.wait_for(reader.readline(),30)
                    if not line: break
                    msg=gp(line)
                    if msg:
                        for client in tuple(clients):
                            if client.transport.get_write_buffer_size()>8192:
                                client.close()
                            else:
                                client.write(msg)
            except (OSError,TimeoutError,ValueError):
                pass
            finally:
                if writer: writer.close()
            await asyncio.sleep(2)
if __name__=='__main__':
    asyncio.run(main())
