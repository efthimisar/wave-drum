import Cocoa
import WebKit
let dir = URL(fileURLWithPath: CommandLine.arguments[1]); let out = CommandLine.arguments[2]
func say(_ s: String) { print(s); fflush(stdout) }
final class Files: NSObject, WKURLSchemeHandler {
  func webView(_ w: WKWebView, start t: WKURLSchemeTask) {
    var p = String(t.request.url!.path.dropFirst()); if p.isEmpty { p = "index.html" }
    var data = (try? Data(contentsOf: dir.appendingPathComponent(p))) ?? Data()
    if p == "index.html" { data.append("<script src=\"icons.js\"></script><script src=\"bridge.js\"></script>".data(using: .utf8)!) }
    let type = ["html": "text/html", "js": "text/javascript", "svg": "image/svg+xml"][(p as NSString).pathExtension] ?? "application/octet-stream"
    t.didReceive(HTTPURLResponse(url: t.request.url!, statusCode: 200, httpVersion: nil, headerFields: ["Content-Type": type])!)
    t.didReceive(data); t.didFinish()
  }
  func webView(_ w: WKWebView, stop t: WKURLSchemeTask) {}
}
let fake = """
window.__errs=[];window.__calls={};window.__bankBytes=0;
addEventListener('error',e=>__errs.push(e.message+' @'+(e.filename||'').split('/').pop()+':'+e.lineno));
addEventListener('unhandledrejection',e=>__errs.push('promise: '+e.reason));
const __L={};window.__JUCE__={backend:{addEventListener:(n,f)=>{(__L[n]=__L[n]||[]).push(f)},emitEvent:(n,d)=>{__calls[d.name]=(__calls[d.name]||0)+1;
if(d.name==='bank')__bankBytes+=d.params[0].length;setTimeout(()=>(__L['__juce__complete']||[]).forEach(f=>f({promiseId:d.resultId,result:''})),1)}}};
"""
let app = NSApplication.shared; app.setActivationPolicy(.regular)
let cfg = WKWebViewConfiguration(); cfg.setURLSchemeHandler(Files(), forURLScheme: "wd")
cfg.userContentController.addUserScript(WKUserScript(source: fake, injectionTime: .atDocumentStart, forMainFrameOnly: true))
let win = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 1110, height: 798), styleMask: [.titled], backing: .buffered, defer: false)
let web = WKWebView(frame: NSRect(x: 0, y: 0, width: 1110, height: 798), configuration: cfg)
win.contentView = web; win.makeKeyAndOrderFront(nil); app.activate(ignoringOtherApps: true)
web.load(URLRequest(url: URL(string: "wd://ui/")!))
func js(_ s: String, _ label: String, _ next: @escaping () -> Void) {
  let t0 = Date(); var done = false
  web.evaluateJavaScript(s) { r, e in if done { return }; done = true; say("\(label) [\(Int(Date().timeIntervalSince(t0)*1000)) ms]: \(r ?? e?.localizedDescription ?? "nil")"); next() }
  DispatchQueue.main.asyncAfter(deadline: .now() + 20) { if !done { done = true; say("\(label): NO ANSWER in 20 s (page hung)"); next() } }
}
func after(_ s: Double, _ f: @escaping () -> Void) { DispatchQueue.main.asyncAfter(deadline: .now() + s, execute: f) }
let steps = "JSON.stringify([...document.querySelectorAll('#seq button')].map(b=>b.dataset.v).join(''))"
func click(_ p: CGPoint) {
  for (type, pr) in [(NSEvent.EventType.leftMouseDown, Float(1)), (.leftMouseUp, 0)] {
    let e = NSEvent.mouseEvent(with: type, location: NSPoint(x: p.x, y: 798 - p.y), modifierFlags: [], timestamp: ProcessInfo.processInfo.systemUptime,
      windowNumber: win.windowNumber, context: nil, eventNumber: 0, clickCount: 1, pressure: pr)!
    win.sendEvent(e)
  }
}
after(5) {
  js("JSON.stringify({errs:__errs.slice(0,10),calls:__calls,bankMB:(__bankBytes/1e6).toFixed(1),icons:document.querySelectorAll('svg.ni').length,w:innerWidth,h:innerHeight,ua:navigator.userAgent})", "state") {
    js("window.__f=0;window.__lag=0;let l=performance.now();const t=()=>{const n=performance.now();__lag=Math.max(__lag,n-l);l=n;setTimeout(t,10)};t();(function f(){__f++;requestAnimationFrame(f)})();''", "start timing") {
      after(5) {
        js("JSON.stringify({frames5s:__f,worstStallMs:Math.round(__lag),calls:__calls,bankMB:(__bankBytes/1e6).toFixed(1)})", "after 5 s") {
          js("(()=>{const o={};for(const [n,q] of [['play','#play'],['step3','#seq button:nth-child(3)']]){const r=document.querySelector(q).getBoundingClientRect();const x=r.x+r.width/2,y=r.y+r.height/2;const h=document.elementFromPoint(x,y);o[n]={x,y,hit:h&&(h.tagName+'#'+h.id+'.'+h.getAttribute('class'))}}return JSON.stringify(o)})()", "hit test") {
            web.evaluateJavaScript("(()=>{const r=document.querySelector('#seq button:nth-child(3)').getBoundingClientRect();return [r.x+r.width/2,r.y+r.height/2]})()") { r, _ in
              js(steps, "steps before") {
                if let a = r as? [Double] { click(CGPoint(x: a[0], y: a[1])) }
                after(2) { js(steps, "steps after real click") {
                  js("document.querySelector('#seq button:nth-child(5)').click();''", "script click") { after(1) { js(steps, "steps after script click") {
                    js("JSON.stringify(__errs.slice(0,10))", "errors at end") {
                      web.takeSnapshot(with: nil) { img, e in
                        if let t = img?.tiffRepresentation, let b = NSBitmapImageRep(data: t), let png = b.representation(using: .png, properties: [:]) { try? png.write(to: URL(fileURLWithPath: out)); say("snapshot saved") } else { say("snapshot failed \(String(describing: e))") }
                        exit(0)
                      } } } } } } } }
          } }
        }
      }
    }
  }
}
after(150) { say("probe timeout"); exit(0) }
app.run()
