import asyncio
import hashlib
import importlib.util
from pathlib import Path
import unittest

path = Path(__file__).resolve().parents[1] / 'tools/adb_one_server.py'
spec = importlib.util.spec_from_file_location('adb_one_server', path)
proxy = importlib.util.module_from_spec(spec)
spec.loader.exec_module(proxy)


class Forwarding(unittest.IsolatedAsyncioTestCase):
    async def test_binary_bytes_and_half_close_preserve_the_response(self):
        payload = bytes(range(256))*1025

        async def upstream(reader, writer):
            data = await reader.read()
            writer.write(hashlib.sha256(data).digest() + data[::-1])
            await writer.drain()
            writer.close()
            await writer.wait_closed()

        target = await asyncio.start_server(upstream, '127.0.0.1', 0)
        port = target.sockets[0].getsockname()[1]
        async def handle(reader, writer):
            await proxy.forward(reader, writer, '127.0.0.1', port)
        server = await asyncio.start_server(handle, '127.0.0.1', 0)
        try:
            reader, writer = await asyncio.open_connection('127.0.0.1', server.sockets[0].getsockname()[1])
            writer.write(payload)
            await writer.drain()
            writer.write_eof()
            data = await asyncio.wait_for(reader.read(), 5)
            self.assertEqual(data, hashlib.sha256(payload).digest()+payload[::-1])
            writer.close()
            await writer.wait_closed()
        finally:
            server.close()
            target.close()
            await server.wait_closed()
            await target.wait_closed()
