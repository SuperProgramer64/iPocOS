// Host-only OCR of an explicit USB screenshot. No daemon or device instrumentation.
import Foundation
import Vision
import ImageIO

guard CommandLine.arguments.count == 2 else {
    fputs("usage: duchamp_scene IMAGE\n", stderr); exit(2)
}
let url = URL(fileURLWithPath: CommandLine.arguments[1])
do {
    let request = VNRecognizeTextRequest()
    request.recognitionLevel = .accurate
    request.recognitionLanguages = ["es-ES", "en-US"]
    request.usesLanguageCorrection = false
    try VNImageRequestHandler(url: url, options: [:]).perform([request])
    let lines = (request.results ?? []).compactMap { $0.topCandidates(1).first?.string }
    let bytes = try JSONSerialization.data(withJSONObject: ["lines": lines], options: [.sortedKeys])
    FileHandle.standardOutput.write(bytes)
    print("")
} catch {
    fputs("scene OCR failed: \(error)\n", stderr); exit(1)
}
