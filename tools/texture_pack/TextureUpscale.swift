// Offline 2x texture upscaler (#469): PS3_DUMP_TEXTURES_DIR dumps -> PS3_HD_TEX_DIR packs.
// Build: sh tools/texture_pack/build.sh    Formats: vendor/ps3recomp/libs/video/rsx_hd_textures.h
import CoreML
import CoreVideo
import Foundation
import Metal

let usage = """
usage: TextureUpscale --dump-dir DIR --out-dir DIR [options]
  --mode sharp        Lanczos + mild unsharp on the GPU (default without --model)
  --model PATH        local 2x RGB Core ML model: .mlpackage, .mlmodel or .mlmodelc
                      (image, or [1,3,H,W] float array in 0...1)
  --tile-size N       model tile, source texels (default 256; a model that does not take it decides)
  --halo N            tile overlap, source texels (default 16, at most a quarter tile)
  --mips authored     level 0 is upscaled, level n+1 is authored level n unchanged (default)
  --mips upscale      every level is the 2x upscale of the same authored level
  --exclude KEY       leave this texture native; repeatable
  --recipe-id ID      cache identity (default: derived from the settings and the model)
  --force             convert again even when the pack entry is current
  --verify-roundtrip  reopen each file, check the header and decode the BC7 blocks
"""

struct Failure: Error, CustomStringConvertible {
    let description: String
    init(_ text: String) { description = text }
}

struct Image {
    let w, h: Int
    var px: [UInt8]     // RGBA8, tight rows
    init(_ w: Int, _ h: Int) { self.w = w; self.h = h; px = [UInt8](repeating: 0, count: w * h * 4) }
}

// MARK: - RSXHDT01

struct Dump {
    let key: [UInt8]
    let fields: [UInt32]    // format, width, height, mips, faces, argb_as_rgba
    let levels: [Image]
}

func hex(_ bytes: [UInt8]) -> String { bytes.map { String(format: "%02x", $0) }.joined() }

func contentKey(_ data: [UInt8]) -> [UInt8] {
    var key = [UInt8](repeating: 0, count: 16)
    rsx_texture_hd_key(data, data.count, &key)
    return key
}

func readDump(_ url: URL, name: String) throws -> Dump {
    let data = [UInt8](try Data(contentsOf: url))
    let header = Int(RSX_HD_HEADER_BYTES)
    guard data.count > header, data.starts(with: Array("RSXHDT01".utf8)) else { throw Failure("not an RSXHDT01 dump") }
    let f = (0..<6).map { i in (0..<4).reduce(UInt32(0)) { $0 | UInt32(data[8 + 4 * i + $1]) << (8 * $1) } }
    guard (0x85...0x88).contains(f[0]), f[4] == 1, f[5] <= (f[0] == 0x85 ? 1 : 0) else { throw Failure("unsupported header \(f)") }
    // The payload is packed raster rows, so describe it as a linear texture without a pitch.
    let linear = f[0] | 0x20
    var chain = [rsx_tex_level](repeating: rsx_tex_level(), count: Int(RSX_MAX_TEXTURE_LEVELS))
    guard rsx_texture_hd_snapshot(nil, 0, nil, 0, linear, f[1], f[2], f[3], 0, 0) == data.count,
          rsx_texture_mip_chain(linear, f[1], f[2], f[3], 0, &chain) == f[3] else { throw Failure("size does not match header \(f)") }
    let key = contentKey(data)
    guard hex(key) == name else { throw Failure("content hash \(hex(key)) does not match the file name") }

    var levels: [Image] = [], offset = header
    for var level in chain.prefix(Int(f[3])) {
        var image = Image(Int(level.w), Int(level.h))
        let ok = data.withUnsafeBufferPointer { src in
            if level.tl.compressed != 0 {
                return rsx_texture_decode_bc_rgba8(&image.px, level.w * 4, src.baseAddress! + offset, level.w, level.h, &level.tl) != 0
            }
            rsx_texture_decode(&image.px, level.w * 4, src.baseAddress! + offset, level.w, level.h, &level.tl, Int32(f[5]))
            return true
        }
        guard ok else { throw Failure("cannot decode level \(levels.count)") }
        offset += Int(level.tl.dst_row_bytes) * Int(level.tl.rows)
        levels.append(image)
    }
    return Dump(key: key, fields: f, levels: levels)
}

/// Tangent-space normals are numbers: neither a colour model nor sharpening may touch them.
/// They average to "straight up" and most texels have unit length; a sky has only the second.
func isNormalMap(_ image: Image) -> Bool {
    var unit = 0, sum = [0, 0, 0]
    for i in stride(from: 0, to: image.px.count, by: 4) {
        var square: Float = 0
        for c in 0..<3 {
            sum[c] += Int(image.px[i + c])
            let v = Float(image.px[i + c]) / 127.5 - 1
            square += v * v
        }
        if abs(square.squareRoot() - 1) < 0.2 { unit += 1 }
    }
    let count = image.w * image.h
    return unit * 2 >= count && abs(sum[0] / count - 128) < 20 && abs(sum[1] / count - 128) < 20 && sum[2] / count > 190
}

/// The dump has no wrap mode. An edge that continues on the opposite side is filtered across the seam.
func tiles(_ image: Image) -> (x: Bool, y: Bool) {
    func seamless(_ n: Int, _ m: Int, _ at: (Int, Int) -> Int) -> Bool {
        guard n >= 4 else { return false }
        func difference(_ a: Int, _ b: Int) -> Int {
            (0..<m).reduce(0) { sum, j in
                sum + (0..<3).reduce(0) { $0 + abs(Int(image.px[at(a, j) + $1]) - Int(image.px[at(b, j) + $1])) }
            }
        }
        return difference(0, n - 1) * 4 <= (difference(0, 1) + difference(n - 2, n - 1)) * 3 + m * 12
    }
    return (seamless(image.w, image.h) { ($1 * image.w + $0) * 4 },
            seamless(image.h, image.w) { ($0 * image.w + $1) * 4 })
}

// MARK: - GPU resampling

/// Lanczos-3 on the stored values. RGB and alpha are separate signals: alpha is linear coverage or
/// a mask, so it is never sharpened and never weights the colour under it.
final class Resampler {
    static let source = """
    #include <metal_stdlib>
    using namespace metal;
    struct Params { int2 src, dst, wrap; };
    static float lanczos(float x) {
        x = abs(x) * M_PI_F;
        return x < 1e-4f ? 1.0f : x >= 3 * M_PI_F ? 0.0f : 3 * sin(x) * sin(x / 3) / (x * x);
    }
    kernel void upscale(device const uchar4* src [[buffer(0)]], device uchar4* dst [[buffer(1)]],
                        constant Params& p [[buffer(2)]], uint2 g [[thread_position_in_grid]]) {
        const float2 at = (float2(g) + 0.5f) * float2(p.src) / float2(p.dst) - 0.5f;
        const int2 base = int2(floor(at));
        float4 sum = 0, soft = 0, lo = 255, hi = 0, lo4 = 255, hi4 = 0;
        float total = 0, softTotal = 0;
        for (int j = -2; j <= 3; ++j) for (int i = -2; i <= 3; ++i) {
            const int2 q = base + int2(i, j);
            const int2 t = select(clamp(q, int2(0), p.src - 1), (q % p.src + p.src) % p.src, p.wrap != 0);
            const float4 c = float4(src[t.y * p.src.x + t.x]);
            const float2 d = float2(q) - at;
            const float w = lanczos(d.x) * lanczos(d.y), b = exp(-dot(d, d));
            sum += c * w; total += w;
            soft += c * b; softTotal += b;
            if (i >= -1 && i <= 2 && j >= -1 && j <= 2) { lo4 = min(lo4, c); hi4 = max(hi4, c); }
            if (i >= 0 && i <= 1 && j >= 0 && j <= 1) { lo = min(lo, c); hi = max(hi, c); }
        }
        const float4 v = clamp(sum / total, lo, hi);                      // no ringing
        const float4 s = clamp(v + 0.35f * (v - soft / softTotal), lo4, hi4);   // mild unsharp
        dst[g.y * p.dst.x + g.x] = uchar4(round(float4(s.rgb, v.a)));
    }
    """
    let queue: MTLCommandQueue, pipeline: MTLComputePipelineState

    init() throws {
        guard let device = MTLCreateSystemDefaultDevice(), let queue = device.makeCommandQueue() else { throw Failure("no Metal device") }
        let options = MTLCompileOptions()
        options.mathMode = .safe
        let library = try device.makeLibrary(source: Self.source, options: options)
        self.queue = queue
        pipeline = try device.makeComputePipelineState(function: library.makeFunction(name: "upscale")!)
    }

    func run(_ image: Image, _ w: Int, _ h: Int, wrap: (x: Bool, y: Bool)) throws -> Image {
        var out = Image(w, h)
        var params = [image.w, image.h, w, h, wrap.x ? 1 : 0, wrap.y ? 1 : 0].map(Int32.init)
        guard let src = queue.device.makeBuffer(bytes: image.px, length: image.px.count),
              let dst = queue.device.makeBuffer(length: out.px.count),
              let commands = queue.makeCommandBuffer(), let encoder = commands.makeComputeCommandEncoder() else { throw Failure("out of GPU memory") }
        encoder.setComputePipelineState(pipeline)
        encoder.setBuffer(src, offset: 0, index: 0)
        encoder.setBuffer(dst, offset: 0, index: 1)
        encoder.setBytes(&params, length: params.count * 4, index: 2)
        encoder.dispatchThreads(MTLSize(width: w, height: h, depth: 1), threadsPerThreadgroup: MTLSize(width: 8, height: 8, depth: 1))
        encoder.endEncoding()
        commands.commit()
        commands.waitUntilCompleted()
        if let error = commands.error { throw error }
        out.px.withUnsafeMutableBytes { $0.copyMemory(from: UnsafeRawBufferPointer(start: dst.contents(), count: $0.count)) }
        return out
    }
}

/// Cut-outs must not gain or lose area against an alpha test: move the level that covers the same
/// fraction as the source back to 128. 0 and 255 stay fixed.
func keepCoverage(_ source: Image, _ out: inout Image) {
    func histogram(_ image: Image) -> [Int] {
        var bins = [Int](repeating: 0, count: 256)
        for i in stride(from: 3, to: image.px.count, by: 4) { bins[Int(image.px[i])] += 1 }
        return bins
    }
    let a = histogram(source), n = source.w * source.h
    let clear = a[...16].reduce(0, +), solid = a[239...].reduce(0, +)
    guard clear * 100 >= n, solid * 100 >= n, (clear + solid) * 10 >= n * 9 else { return }
    let want = Double(a[128...].reduce(0, +)) / Double(n) * Double(out.w * out.h)
    let b = histogram(out)
    var covered = b[192...].reduce(0, +), best = 192, error = abs(Double(covered) - want)
    for t in (64..<192).reversed() {
        covered += b[t]
        let e = abs(Double(covered) - want)
        if e < error || (e == error && abs(t - 128) < abs(best - 128)) { best = t; error = e }
    }
    let map = (0..<256).map { UInt8($0 < best ? $0 * 128 / best : 128 + ($0 - best) * 127 / (255 - best)) }
    for i in stride(from: 3, to: out.px.count, by: 4) { out.px[i] = map[Int(out.px[i])] }
}

// MARK: - Core ML

final class Model {
    let model: MLModel, placement: String, tile: Int, halo: Int
    let temporary: URL?      // the compiled copy; Core ML may map it while the model lives
    private let input, output: MLFeatureDescription

    init(_ url: URL, tile: Int, halo: Int) async throws {
        let config = MLModelConfiguration()
        config.computeUnits = .all
        let ready = url.pathExtension == "mlmodelc"
        let compiled = ready ? url : try await MLModel.compileModel(at: url)
        temporary = ready ? nil : compiled
        model = try await MLModel.load(contentsOf: compiled, configuration: config)
        let d = model.modelDescription
        guard d.inputDescriptionsByName.count == 1, let i = d.inputDescriptionsByName.values.first,
              d.outputDescriptionsByName.count == 1, let o = d.outputDescriptionsByName.values.first else {
            throw Failure("the model must have one input and one output")
        }
        (input, output) = (i, o)
        var own: [Int], accepts: Bool      // the model's default height and width; whether --tile-size fits
        if let c = i.imageConstraint {
            own = [c.pixelsHigh, c.pixelsWide]
            let sizes = c.sizeConstraint
            accepts = sizes.type == .range ? NSLocationInRange(tile, sizes.pixelsWideRange) && NSLocationInRange(tile, sizes.pixelsHighRange)
                : sizes.enumeratedImageSizes.contains { $0.pixelsWide == tile && $0.pixelsHigh == tile }
        } else if let c = i.multiArrayConstraint {
            let shape = c.shape.map(\.intValue), shapes = c.shapeConstraint
            guard shape.count == 4, shape[0] == 1, shape[1] == 3 else { throw Failure("model input shape \(shape) is not [1,3,H,W]") }
            own = Array(shape[2...])
            accepts = shapes.type == .range ? shapes.sizeRangeForDimension[2...].allSatisfy { NSLocationInRange(tile, $0.rangeValue) }
                : shapes.enumeratedShapes.contains { $0.map(\.intValue) == [1, 3, tile, tile] }
        } else { throw Failure("the model input is neither an image nor an array") }
        guard accepts || own[0] == own[1] else { throw Failure("the model tile \(own) is not square") }
        self.tile = accepts ? tile : own[0]
        self.halo = halo
        guard halo >= 2, halo % 2 == 0, halo * 4 <= self.tile else { throw Failure("--halo must be even, from 2 to a quarter of the \(self.tile) texel tile") }

        // Where Core ML plans to run each operation; .all only says what it may use.
        var counts: [String: Int] = [:]
        func count(_ device: MLComputeDevice?) {
            switch device {
            case .cpu: counts["CPU", default: 0] += 1
            case .gpu: counts["GPU", default: 0] += 1
            case .neuralEngine: counts["ANE", default: 0] += 1
            default: break      // constants have no device
            }
        }
        let plan = try await MLComputePlan.load(contentsOf: compiled, configuration: config)
        switch plan.modelStructure {
        case .neuralNetwork(let network): network.layers.forEach { count(plan.deviceUsage(for: $0)?.preferred) }
        case .program(let program): program.functions["main"]?.block.operations.forEach { count(plan.deviceUsage(for: $0)?.preferred) }
        default: break
        }
        placement = "computeUnits=all planned " + (counts.isEmpty ? "unknown" : counts.sorted { $0.key < $1.key }.map { "\($0.key):\($0.value)" }.joined(separator: ","))
    }

    /// RGB of the exact 2x image; alpha is left at 0.
    func run(_ image: Image, wrap: (x: Bool, y: Bool)) throws -> Image {
        let step = tile - 2 * halo, side = 2 * tile
        func fold(_ v: Int, _ n: Int, _ wrap: Bool) -> Int { wrap ? (v % n + n) % n : min(max(v, 0), n - 1) }
        var origins: [(Int, Int)] = []
        for y in stride(from: 0, to: image.h, by: step) { for x in stride(from: 0, to: image.w, by: step) { origins.append((x - halo, y - halo)) } }
        // Drop the outer half of the halo, cross-fade over the next halo width.
        let ramp = (0..<side).map { i in min(1, max(0, (Float(min(i, side - 1 - i)) + 0.5 - Float(halo)) / Float(2 * halo))) }
        var out = Image(image.w * 2, image.h * 2)
        var sum = [Float](repeating: 0, count: out.w * out.h * 4)
        for origin in origins {
            let columns = (0..<tile).map { fold(origin.0 + $0, image.w, wrap.x) * 4 }
            let rows = (0..<tile).map { fold(origin.1 + $0, image.h, wrap.y) * image.w * 4 }
            // One prediction per tile: a failed batch prediction returns NSNull instead of throwing.
            let result = try model.prediction(from: MLDictionaryFeatureProvider(dictionary: [input.name: feature(image, rows, columns)]))
            guard let value = result.featureValue(for: output.name) else { throw Failure("the model returned nothing") }
            let rgb = try planes(value, side)
            let x0 = origin.0 * 2, y0 = origin.1 * 2
            for y in max(0, -y0)..<min(side, out.h - y0) {
                for x in max(0, -x0)..<min(side, out.w - x0) {
                    let w = ramp[x] * ramp[y]
                    if w == 0 { continue }
                    let to = ((y0 + y) * out.w + x0 + x) * 4, from = y * side + x
                    for c in 0..<3 { sum[to + c] += w * rgb[c * side * side + from] }
                    sum[to + 3] += w
                }
            }
        }
        for i in stride(from: 0, to: sum.count, by: 4) {
            for c in 0..<3 {
                let v = sum[i + c] / sum[i + 3]
                guard v.isFinite else { throw Failure("the model returned a non-finite value") }
                out.px[i + c] = UInt8(min(255, max(0, v.rounded())))
            }
        }
        return out
    }

    private func feature(_ image: Image, _ rows: [Int], _ columns: [Int]) throws -> MLFeatureValue {
        if input.type == .multiArray {
            var scalars = [Float](); scalars.reserveCapacity(3 * tile * tile)
            for c in 0..<3 { for y in rows { for x in columns { scalars.append(Float(image.px[y + x + c]) / 255) } } }
            return MLFeatureValue(shapedArray: MLShapedArray(scalars: scalars, shape: [1, 3, tile, tile]))
        }
        var made: CVPixelBuffer?
        CVPixelBufferCreate(nil, tile, tile, kCVPixelFormatType_32BGRA, [kCVPixelBufferIOSurfacePropertiesKey: [:] as CFDictionary] as CFDictionary, &made)
        guard let buffer = made else { throw Failure("no pixel buffer") }
        CVPixelBufferLockBaseAddress(buffer, [])
        defer { CVPixelBufferUnlockBaseAddress(buffer, []) }
        let base = CVPixelBufferGetBaseAddress(buffer)!.assumingMemoryBound(to: UInt8.self), pitch = CVPixelBufferGetBytesPerRow(buffer)
        for (j, y) in rows.enumerated() {
            for (i, x) in columns.enumerated() {
                let to = base + j * pitch + i * 4
                (to[0], to[1], to[2], to[3]) = (image.px[y + x + 2], image.px[y + x + 1], image.px[y + x], 255)
            }
        }
        return MLFeatureValue(pixelBuffer: buffer)
    }

    /// Planar RGB in 0...255.
    private func planes(_ value: MLFeatureValue, _ side: Int) throws -> [Float] {
        if let array = value.multiArrayValue {
            let shape = array.shape.map(\.intValue)
            guard shape == [1, 3, side, side] else { throw Failure("model output \(shape) is not 2x RGB [1, 3, \(side), \(side)]") }
            return MLShapedArray<Float>(converting: array).scalars.map { $0 * 255 }
        }
        guard let buffer = value.imageBufferValue else { throw Failure("the model output is neither an image nor an array") }
        let w = CVPixelBufferGetWidth(buffer), h = CVPixelBufferGetHeight(buffer)
        guard w == side, h == side, CVPixelBufferGetPixelFormatType(buffer) == kCVPixelFormatType_32BGRA else {
            throw Failure("model output \(w)x\(h) is not a 2x RGB image (\(side)x\(side))")
        }
        CVPixelBufferLockBaseAddress(buffer, .readOnly)
        defer { CVPixelBufferUnlockBaseAddress(buffer, .readOnly) }
        let base = CVPixelBufferGetBaseAddress(buffer)!.assumingMemoryBound(to: UInt8.self), pitch = CVPixelBufferGetBytesPerRow(buffer)
        var out = [Float](repeating: 0, count: 3 * side * side)
        for c in 0..<3 { for y in 0..<side { for x in 0..<side { out[(c * side + y) * side + x] = Float(base[y * pitch + x * 4 + 2 - c]) } } }
        return out
    }
}

// MARK: - RSXBC701

/// Threshold 0 makes libate search every mode it has. Never set at_flags_weight_channels_equally:
/// libate crashes with it on some textures (macOS 27.3).
let bc7 = at_encoder_create(at_texel_format_rgba8_unorm, at_alpha_not_premultiplied, at_block_format_bc7, at_alpha_not_premultiplied, nil)

func encodeBC7(_ image: Image) throws -> [UInt8] {
    guard let bc7 else { throw Failure("this macOS has no BC7 encoder") }
    let bw = (image.w + 3) / 4, bh = (image.h + 3) / 4
    var texels = image
    if image.w % 4 != 0 || image.h % 4 != 0 {   // whole blocks, tail filled with the edge texels
        texels = Image(bw * 4, bh * 4)
        for y in 0..<texels.h { for x in 0..<texels.w { for c in 0..<4 {
            texels.px[(y * texels.w + x) * 4 + c] = image.px[(min(y, image.h - 1) * image.w + min(x, image.w - 1)) * 4 + c]
        } } }
    }
    var blocks = [UInt8](repeating: 0, count: bw * bh * 16)
    let error = texels.px.withUnsafeBytes { src in
        blocks.withUnsafeMutableBytes { dst in
            var from = at_texel_region_t(texels: UnsafeMutableRawPointer(mutating: src.baseAddress!),
                                         validSize: at_size_t(x: UInt32(texels.w), y: UInt32(texels.h), z: 1),
                                         rowBytes: texels.w * 4, sliceBytes: src.count)
            var to = at_block_buffer_t(blocks: dst.baseAddress!, rowBytes: bw * 16, sliceBytes: dst.count)
            return at_encoder_compress_texels(bc7, &from, &to, 0, at_flags_default)
        }
    }
    guard error >= 0 else { throw Failure("BC7 encoder error \(error)") }
    blocks.withUnsafeMutableBufferPointer { blocks in
        nonisolated(unsafe) let blocks = blocks
        DispatchQueue.concurrentPerform(iterations: bh) { by in
            var texel = [UInt8](repeating: 0, count: 64)
            for bx in 0..<bw {
                var opaque = true
                for i in 0..<64 {
                    texel[i] = texels.px[((by * 4 + i / 16) * texels.w + bx * 4) * 4 + i % 16]
                    if i % 4 == 3, texel[i] != 255 { opaque = false }
                }
                if !opaque { bc7_alpha_block(texel, blocks.baseAddress! + (by * bw + bx) * 16) }
            }
        }
    }
    return blocks
}

func packHeader(_ dump: Dump, payload: Int) -> [UInt8] {
    let f = dump.fields
    func le(_ v: UInt64, _ n: Int) -> [UInt8] { (0..<n).map { UInt8(truncatingIfNeeded: v >> (8 * $0)) } }
    return Array("RSXBC701".utf8) + dump.key + (f + [2, f[1] * 2, f[2] * 2, f[3], 1, 1]).flatMap { le(UInt64($0), 4) } + le(UInt64(payload), 8)
}

/// Reopens the file and returns the RMSE of the decoded blocks against what was encoded.
func verify(_ url: URL, _ dump: Dump, _ levels: [Image]) throws -> Double {
    let file = [UInt8](try Data(contentsOf: url)), header = Int(RSX_HD_BC7_HEADER)
    let payload = levels.reduce(0) { $0 + 16 * (($1.w + 3) / 4) * (($1.h + 3) / 4) }
    guard file.count == header + payload, Array(file[..<header]) == packHeader(dump, payload: payload) else { throw Failure("the written file does not match its contract") }
    var offset = header, squares = 0.0, count = 0
    for level in levels {
        let bw = (level.w + 3) / 4, bh = (level.h + 3) / 4
        var rows = [Double](repeating: 0, count: bh)
        rows.withUnsafeMutableBufferPointer { rows in
            nonisolated(unsafe) let rows = rows
            DispatchQueue.concurrentPerform(iterations: bh) { by in
                var texel = [UInt8](repeating: 0, count: 64), sum = 0
                for bx in 0..<bw {
                    file.withUnsafeBytes { bcdec_bc7($0.baseAddress! + offset + (by * bw + bx) * 16, &texel, 16) }
                    for y in 0..<min(4, level.h - by * 4) { for x in 0..<min(4, level.w - bx * 4) { for c in 0..<4 {
                        let d = Int(texel[(y * 4 + x) * 4 + c]) - Int(level.px[((by * 4 + y) * level.w + bx * 4 + x) * 4 + c])
                        sum += d * d
                    } } }
                }
                rows[by] = Double(sum)
            }
        }
        offset += bw * bh * 16
        squares += rows.reduce(0, +)
        count += level.px.count
    }
    let rmse = (squares / Double(count)).squareRoot()
    guard rmse < 16 else { throw Failure(String(format: "decoded blocks are wrong: RMSE %.1f", rmse)) }
    return rmse
}

// MARK: - main

@main
struct TextureUpscale {
    static func main() async {
        setvbuf(stdout, nil, _IOLBF, 0)
        do { exit(try await run() ? 0 : 1) } catch {
            FileHandle.standardError.write(Data("TextureUpscale: \(error)\n".utf8))
            exit(2)
        }
    }

    static func run() async throws -> Bool {
        var option: [String: String] = [:], flags = Set<String>(), excluded = Set<String>()
        var arguments = CommandLine.arguments.dropFirst()
        while let name = arguments.popFirst() {
            switch name {
            case "--help": print(usage); return true
            case "--force", "--verify-roundtrip": flags.insert(name)
            case "--dump-dir", "--out-dir", "--mode", "--model", "--tile-size", "--halo", "--mips", "--recipe-id", "--exclude":
                guard let value = arguments.popFirst(), !value.isEmpty, !value.contains("\n") else { throw Failure("\(name) needs a value\n\(usage)") }
                if name == "--exclude" { excluded.insert(value.lowercased()) } else { option[name] = value }
            default: throw Failure("unknown argument \(name)\n\(usage)")
            }
        }
        guard let dumpPath = option["--dump-dir"], let outPath = option["--out-dir"] else { throw Failure("--dump-dir and --out-dir are required\n\(usage)") }
        guard option["--mode"] ?? "sharp" == "sharp", option["--mode"] == nil || option["--model"] == nil else { throw Failure("use --mode sharp or --model PATH") }
        let mips = option["--mips"] ?? "authored"
        guard ["upscale", "authored"].contains(mips) else { throw Failure("--mips is upscale or authored") }
        guard let tile = Int(option["--tile-size"] ?? "256"), (16...2048).contains(tile), let halo = Int(option["--halo"] ?? "16") else { throw Failure("bad --tile-size or --halo") }

        let files = FileManager.default, started = Date()
        let dumpDir = URL(fileURLWithPath: dumpPath), outDir = URL(fileURLWithPath: outPath)
        let names = try files.contentsOfDirectory(atPath: dumpPath).filter { $0.hasSuffix(".rsxdump") }.map { String($0.dropLast(8)) }.sorted()
        guard !names.isEmpty else { throw Failure("no .rsxdump files in \(dumpPath)") }

        var mutable = Set<String>()
        let manifest = dumpDir.appendingPathComponent("manifest.jsonl")
        if files.fileExists(atPath: manifest.path) {
            for line in try String(contentsOf: manifest, encoding: .utf8).split(separator: "\n") {
                guard let event = try? JSONSerialization.jsonObject(with: Data(line.utf8)) as? [String: Any] else {
                    print("warning: unreadable manifest line: \(line.prefix(80))"); continue
                }
                if event["event"] as? String == "mutable", let key = event["key"] as? String { mutable.insert(key) }
            }
        }

        let gpu = try Resampler()
        var model: Model?, recipe = "sharp-1"
        defer { if let copy = model?.temporary { try? files.removeItem(at: copy) } }
        if let path = option["--model"] {
            let url = URL(fileURLWithPath: path).standardizedFileURL
            guard files.fileExists(atPath: url.path) else { throw Failure("no model at \(path)") }
            model = try await Model(url, tile: tile, halo: halo)
            let parts = (files.subpaths(atPath: url.path) ?? []).sorted().map { url.appendingPathComponent($0) }
            let contents = try (parts.isEmpty ? [url] : parts).filter { !$0.hasDirectoryPath && files.isReadableFile(atPath: $0.path) }
                .compactMap { part in try part.resourceValues(forKeys: [.isRegularFileKey]).isRegularFile == true ? contentKey([UInt8](try Data(contentsOf: part))) : nil }
            recipe = "model-1-\(hex(contentKey(contents.flatMap { $0 })))-\(model!.tile)-\(halo)"
        }
        recipe = option["--recipe-id"] ?? "\(recipe)-\(mips)"

        // recipes.txt: "<key> <hash of the pack file> <recipe>", the last line for a key wins.
        try files.createDirectory(at: outDir, withIntermediateDirectories: true)
        let ledgerURL = outDir.appendingPathComponent("recipes.txt")
        var done: [String: String] = [:]
        if !files.fileExists(atPath: ledgerURL.path) { try Data().write(to: ledgerURL) }
        for line in try String(contentsOf: ledgerURL, encoding: .utf8).split(separator: "\n") {
            done[String(line.prefix(32))] = String(line.dropFirst(33))
        }
        let ledger = try FileHandle(forWritingTo: ledgerURL)
        try ledger.seekToEnd()

        var formats: [String: Int] = [:], skipped: [String: Int] = [:], converted = 0, current = 0, failed = 0, bytes = 0
        var worst = 0.0, total = 0.0
        for name in names {
            let target = outDir.appendingPathComponent(name + ".rsxbc7")
            func skip(_ why: String) throws {
                skipped[why, default: 0] += 1
                if files.fileExists(atPath: target.path) {      // from an earlier run: the game would still load it
                    try files.removeItem(at: target)
                    print("\(name) \(why): removed its old pack entry")
                }
            }
            do {
                if mutable.contains(name) { try skip("mutable"); continue }
                if excluded.contains(name) { try skip("excluded"); continue }
                if !flags.contains("--force"), let entry = done[name], let old = try? Data(contentsOf: target),
                   entry == "\(hex(contentKey([UInt8](old)))) \(recipe)" { current += 1; continue }
                try autoreleasepool {
                    let dump = try readDump(dumpDir.appendingPathComponent(name + ".rsxdump"), name: name)
                    let w = Int(dump.fields[1]) * 2, h = Int(dump.fields[2]) * 2
                    let size = dump.levels.indices.reduce(0) { $0 + 16 * ((max(1, w >> $1) + 3) / 4) * ((max(1, h >> $1) + 3) / 4) }
                    if size > Int(RSX_HD_PENDING_MAX) { try skip("larger than the game loads"); return }
                    if isNormalMap(dump.levels[0]) { try skip("normal map"); return }

                    let wrap = tiles(dump.levels[0])
                    let levels = try dump.levels.indices.map { m -> Image in
                        let dw = max(1, w >> m), dh = max(1, h >> m)
                        if mips == "authored", m > 0 { return dump.levels[m - 1] }      // already dw x dh
                        let source = dump.levels[m]
                        var out = try gpu.run(source, dw, dh, wrap: wrap)
                        // shortcut: odd NPOT levels are not exactly 2x and stay on the GPU filter, until a pack needs them
                        if let model, dw == source.w * 2, dh == source.h * 2 {
                            var rgb = try model.run(source, wrap: wrap)
                            for i in stride(from: 3, to: rgb.px.count, by: 4) { rgb.px[i] = out.px[i] }
                            out = rgb
                        }
                        keepCoverage(source, &out)
                        return out
                    }
                    let payload = try levels.flatMap(encodeBC7)
                    let file = packHeader(dump, payload: payload.count) + payload
                    try Data(file).write(to: target, options: .atomic)      // temporary file, then rename
                    if flags.contains("--verify-roundtrip") {
                        do { let e = try verify(target, dump, levels); worst = max(worst, e); total += e } catch {
                            try files.removeItem(at: target)
                            throw error
                        }
                    }
                    try ledger.write(contentsOf: Data("\(name) \(hex(contentKey(file))) \(recipe)\n".utf8))
                    formats[["ARGB8", "BC1", "BC2", "BC3"][Int(dump.fields[0]) - 0x85], default: 0] += 1
                    converted += 1
                    bytes += file.count
                }
            } catch {
                failed += 1
                print("\(name) FAILED: \(error)")
            }
        }

        func list(_ counts: [String: Int]) -> String { counts.isEmpty ? "none" : counts.sorted { $0.key < $1.key }.map { "\($0.key) \($0.value)" }.joined(separator: ", ") }
        print("dumps \(names.count): converted \(converted), current \(current), skipped \(skipped.values.reduce(0, +)), failed \(failed)")
        print("formats: \(list(formats)); skipped: \(list(skipped))")
        print("recipe: \(recipe); encoder: libate BC7, macOS \(ProcessInfo.processInfo.operatingSystemVersionString)")
        print("compute: resample GPU \(gpu.queue.device.name)" + (model.map { ", model \($0.placement)" } ?? ", computeUnits n/a (no model)"))
        if flags.contains("--verify-roundtrip"), converted > 0 { print(String(format: "round trip: %d verified, RMSE mean %.2f worst %.2f of 255", converted, total / Double(converted), worst)) }
        print(String(format: "output %.1f MiB in %.2f s", Double(bytes) / 1_048_576, Date().timeIntervalSince(started)))
        return failed == 0
    }
}
