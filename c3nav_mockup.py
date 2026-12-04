from http.server import HTTPServer, BaseHTTPRequestHandler
import json

class MockC3Nav(BaseHTTPRequestHandler):
    def do_POST(self):
        length = int(self.headers.get("Content-Length", 0))
        body = self.rfile.read(length).decode("utf-8")
        print(f"\n[c3nav POST] {self.path} | Key={self.headers.get('X-API-Key')}")
        print(json.dumps(json.loads(body), indent=2))
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.end_headers()
        self.wfile.write(b'{"location":{"title":"Test Hall 1"}}')

HTTPServer(("0.0.0.0", 8080), MockC3Nav).serve_forever()

