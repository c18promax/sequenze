# A little Backblaze B2 for the tests: fake_b2.py <port>. One key "K:S" sees "amico1/"; "/_/..." changes how it behaves.
import base64, hashlib, json, sys, time, urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
port = int(sys.argv[1]); base = f'http://127.0.0.1:{port}'
S = dict(files={'altri/segreto.txt': (b'x', '0')}, token=1, key=True, fail=0, cut=0, n=1)
class H(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.0'
    def log_message(self, *a): pass
    def out(self, code, body, kind='application/json'):
        if not isinstance(body, bytes): body = json.dumps(body).encode()
        self.send_response(code); self.send_header('Content-Type', kind); self.send_header('Content-Length', str(len(body))); self.end_headers(); self.wfile.write(body)
    def ok(self): return self.headers.get('Authorization') == f'T{S["token"]}'
    def do_GET(self):
        p = urllib.parse.unquote(self.path)
        if p.startswith('/_/'):
            if p == '/_/keys': return self.out(200, S.get('keys', {}))
            what, _, v = p[3:].partition('='); S[what] = json.loads(v); return self.out(200, {})
        if p.startswith('/b2api/v3/b2_authorize_account'):
            if not S['key'] or self.headers.get('Authorization') != 'Basic ' + base64.b64encode(b'K:S').decode(): return self.out(401, dict(status=401, code='unauthorized'))
            return self.out(200, dict(accountId='A', authorizationToken=f'T{S["token"]}', apiInfo=dict(storageApi=dict(apiUrl=base, downloadUrl=base, bucketId='B', bucketName='secchio', namePrefix='amico1/', capabilities=['writeKeys', 'deleteKeys', 'writeBuckets', 'listBuckets'] if S.get('admin') else []))))
        if not self.ok(): return self.out(401, dict(status=401, code='expired_auth_token'))
        n = p[len('/file/secchio/'):]
        if n not in S['files'] or not n.startswith('amico1/'): return self.out(404, dict(status=404, code='not_found'))
        d = S['files'][n][0]
        if S['cut'] > 0:
            S['cut'] -= 1; self.send_response(200); self.send_header('Content-Length', str(len(d))); self.end_headers(); self.wfile.write(d[:len(d)//2]); return
        self.out(200, d, 'application/octet-stream')
    def do_POST(self):
        d = self.rfile.read(int(self.headers.get('Content-Length', 0)))
        if d.startswith(b'\r\n'): d = d[2:] + self.rfile.read(2) # JUCE on Linux ends the headers twice
        if self.path == '/up':
            if S['fail'] > 0: S['fail'] -= 1; return self.out(503, dict(status=503, code='service_unavailable'))
            if self.headers.get('Authorization') != 'UP': return self.out(401, {})
            if hashlib.sha1(d).hexdigest() != self.headers['X-Bz-Content-Sha1']: return self.out(400, dict(status=400, code='bad_request'))
            n = urllib.parse.unquote(self.headers['X-Bz-File-Name'])
            if not n.startswith('amico1/'): return self.out(401, {})
            S['n'] += 1; S['files'][n] = (d, str(S['n'])); return self.out(200, dict(fileId=str(S['n'])))
        if not self.ok(): return self.out(401, dict(status=401, code='expired_auth_token'))
        q = json.loads(d or b'{}'); what = self.path.rsplit('/', 1)[1]
        if S.get('admin'):
            if what == 'b2_list_buckets': return self.out(200, dict(buckets=S.setdefault('buckets', [])))
            if what == 'b2_create_bucket':
                b = dict(bucketId='B%d' % len(S.setdefault('buckets', [])), bucketName=q['bucketName'], bucketType=q['bucketType']); S['buckets'].append(b); return self.out(200, b)
            if what == 'b2_create_key':
                S['n'] += 1; k = dict(applicationKeyId='id%d' % S['n'], applicationKey='chiave%d' % S['n'], namePrefix=q['namePrefix'], bucketId=q['bucketId'], capabilities=q['capabilities'], valid=q['validDurationInSeconds'])
                S.setdefault('keys', {})[k['applicationKeyId']] = k; return self.out(200, k)
            if what == 'b2_delete_key':
                return self.out(200, S['keys'].pop(q['applicationKeyId'])) if q['applicationKeyId'] in S.get('keys', {}) else self.out(400, dict(status=400, code='bad_request', message='no such key'))
        if what == 'b2_get_upload_url': return self.out(200, dict(uploadUrl=base + '/up', authorizationToken='UP'))
        if what == 'b2_list_file_names':
            if not q['prefix'].startswith('amico1/'): return self.out(401, dict(status=401, code='unauthorized'))
            all_ = sorted(k for k in S['files'] if k.startswith(q['prefix']) and k >= q.get('startFileName', ''))
            two = all_[:2] # two at a time, to try the next page
            return self.out(200, dict(files=[dict(fileName=k, fileId=S['files'][k][1], contentLength=len(S['files'][k][0])) for k in two], nextFileName=all_[2] if len(all_) > 2 else None))
        if what == 'b2_delete_file_version':
            if q['fileName'] in S['files']: del S['files'][q['fileName']]; return self.out(200, {})
            return self.out(400, dict(status=400, code='file_not_present'))
        self.out(400, {})
ThreadingHTTPServer(('127.0.0.1', port), H).serve_forever()
