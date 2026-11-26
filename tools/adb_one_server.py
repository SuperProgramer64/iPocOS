#!/usr/bin/env python3
"""Forward legacy localhost ADB clients to the sole USB-owning server.

Some GUI clients insist on 5037 while this project's modern USB backend uses
5038. Forward protocol bytes without opening USB or changing ADB requests.
"""
import asyncio
import sys


async def forward(reader, writer, target_host='127.0.0.1', target_port=5038):
    upstream = None
    try:
        remote, upstream = await asyncio.open_connection(target_host, target_port)

        async def pump(source, sink):
            while data := await source.read(65536):
                sink.write(data)
                await sink.drain()
            if sink.can_write_eof():
                sink.write_eof()

        await asyncio.gather(pump(reader, upstream), pump(remote, writer))
    except (OSError, ConnectionError) as error:
        print('ADB forwarding:', error, file=sys.stderr, flush=True)
    finally:
        for stream in (upstream, writer):
            if stream:
                stream.close()
                try:
                    await stream.wait_closed()
                except (OSError, ConnectionError):
                    pass


async def main():
    server = await asyncio.start_server(forward, '127.0.0.1', 5037)
    async with server:
        await server.serve_forever()


if __name__ == '__main__':
    asyncio.run(main())
