#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""One newline-JSON request, or an interactive connection for leased input."""
import argparse
import base64
import json
from pathlib import Path
import socket
import sys

from xmb_debug_server import MAX_RESPONSE


class Client:
    def __init__(self, port, timeout=5.0):
        self.sock=socket.create_connection(('127.0.0.1',port),timeout=timeout)
        self.stream=self.sock.makefile('rb')
        self.sequence=0

    def call(self, cmd, **params):
        self.sequence+=1
        self.sock.sendall((json.dumps(dict(params,id=self.sequence,cmd=cmd),allow_nan=False)+'\n').encode())
        raw=self.stream.readline(MAX_RESPONSE+1)
        if len(raw)>MAX_RESPONSE or not raw.endswith(b'\n'):raise ValueError('Incomplete or oversized TCP response')
        value=json.loads(raw)
        if value.get('id')!=self.sequence:raise ValueError('TCP response ID differs')
        if not value.get('ok'):raise ValueError(value.get('error','TCP command failed'))
        return value

    def close(self):
        self.stream.close();self.sock.close()

    def __enter__(self):return self
    def __exit__(self,*_):self.close()


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('cmd',nargs='?');p.add_argument('params',nargs='*')
    p.add_argument('--request-file',type=Path,help='Read cmd/parameters from JSON; avoids shell quoting')
    p.add_argument('--port',type=int,default=4390)
    p.add_argument('--png',type=Path,help='Save a screenshot URI as a new PNG')
    args=p.parse_args();params={}
    if args.request_file:
        if args.cmd or args.params:p.error('Select a command or --request-file')
        params=json.loads(args.request_file.read_bytes())
        if not isinstance(params,dict) or type(params.get('cmd')) is not str:p.error('Request file requires cmd')
        args.cmd=params.pop('cmd');params.pop('id',None)
    if not args.cmd:p.error('Supply a command or --request-file')
    for value in args.params:
        key,sep,text=value.partition('=')
        if not sep:p.error('Parameters use key=JSON, e.g. count=10 or buttons=["left"]')
        params[key]=json.loads(text)
    # A one-shot set_input would immediately release at disconnect. Hold the
    # connection until expiry so CLI presses have their requested duration.
    with Client(args.port) as client:
        result=client.call(args.cmd,**params)
        if args.cmd=='set_input':
            import time
            time.sleep(params.get('duration_ms',150)/1000)
            client.call('clear_input')
    if args.png:
        if args.cmd!='screenshot' or args.png.exists():raise ValueError('Use screenshot with a fresh PNG path')
        prefix='data:image/png;base64,'
        if not result.get('uri','').startswith(prefix):raise ValueError('Expected PNG URI')
        data=base64.b64decode(result.pop('uri')[len(prefix):],validate=True)
        if not data.startswith(b'\x89PNG\r\n\x1a\n'):raise ValueError('Invalid PNG signature')
        args.png.write_bytes(data);result['png']=str(args.png)
    print(json.dumps(result))
    return 0


if __name__=='__main__':raise SystemExit(main())
