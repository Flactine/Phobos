#include "SHPScale.h"
#include <Ext/Unit/Body.h>
#include <Surface.h>
#include <TacticalClass.h>
#include <Utilities/Debug.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <list>
#include <unordered_map>

namespace
{
	constexpr size_t CacheBudget = 64 * 1024 * 1024;
	constexpr size_t MaxFrameBytes = CacheBudget / 2 - sizeof(SHPFile);
	constexpr size_t MaxEntries = 512;
	struct DrawContext
	{
		UnitClass* Object = nullptr;
		SHPStruct* Body = nullptr;
		SHPStruct* Turret = nullptr;
		double Scale = 1.0;
	};
	DrawContext Current;
	std::vector<DrawContext> Contexts;
	unsigned Reports = 0;

	struct Key
	{
		SHPStruct* Source;
		int Frame, CanvasWidth, CanvasHeight, Left, Top, Width, Height;
		bool operator==(const Key&) const = default;
	};
	struct Hash
	{
		size_t operator()(const Key& key) const
		{
			size_t hash = reinterpret_cast<size_t>(key.Source);
			for (int value : { key.Frame, key.CanvasWidth, key.CanvasHeight,
				key.Left, key.Top, key.Width, key.Height })
				hash ^= size_t(value) + 0x9E3779B9u + (hash << 6) + (hash >> 2);
			return hash;
		}
	};
	struct Entry { Key Identity; std::vector<byte> Shape; };
	std::list<Entry> Frames;
	std::unordered_map<Key, std::list<Entry>::iterator, Hash> Lookup;
	size_t CacheBytes = 0;

	void Report(const char* state, const char* reason, int frame)
	{
		if (Reports++ >= 32) return;
		Debug::Log("SHPScale: revision=1 phase=draw state=%s reason=%s unit=%u scale=%.6f image-frame=%d cache-entries=%u cache-bytes=%u pid=%lu tick=%lu.\n",
			state, reason, Current.Object ? Current.Object->UniqueID : 0,
			Current.Scale, frame, unsigned(Frames.size()), unsigned(CacheBytes), GetCurrentProcessId(), GetTickCount());
	}

	bool MakeKey(SHPStruct* source, SHPFile* file, int frame, double scale, Key& key)
	{
		if (!file || frame < 0 || frame >= file->Frames || !std::isfinite(scale) || scale <= 0.0)
			return false;
		const auto& header = file->GetFrameHeader(frame);
		if (file->Width <= 0 || file->Height <= 0 || header.Width <= 0 || header.Height <= 0 || !header.Offset)
			return false;
		const double cw = file->Width * scale, ch = file->Height * scale;
		const double w = header.Width * scale, h = header.Height * scale;
		const double x = header.Left * scale, y = header.Top * scale;
		// Native SHP geometry is signed 16-bit. Keep both metadata and allocations
		// representable; invalid requests retain the native image with a diagnostic.
		if (std::max({ cw, ch, w, h, std::abs(x), std::abs(y) }) > 32767.0)
			return false;
		key = { source, frame, std::max(1, int(std::lround(cw))), std::max(1, int(std::lround(ch))),
			int(std::lround(x)), int(std::lround(y)), std::max(1, int(std::lround(w))), std::max(1, int(std::lround(h))) };
		return size_t(key.Width) * key.Height <= MaxFrameBytes;
	}

	bool Decode(SHPFile* file, int frame, std::vector<byte>& pixels)
	{
		const auto& header = file->GetFrameHeader(frame);
		const int w = header.Width, h = header.Height;
		if (size_t(w) * h > MaxFrameBytes || header.Offset < int(sizeof(SHPStruct) + file->Frames * sizeof(SHPFrame)))
			return false;
		const auto* input = reinterpret_cast<const byte*>(file) + header.Offset;
		pixels.assign(size_t(w) * h, 0);
		if (!(header.Flags & 2))
		{
			std::memcpy(pixels.data(), input, pixels.size());
			return true;
		}
		// The same row-prefixed zero-run encoding consumed by the native SHP
		// RLE blitters. Palette indices (including transparent zero) stay intact.
		for (int y = 0; y < h; ++y)
		{
			const unsigned length = input[0] | (unsigned(input[1]) << 8);
			if (length < 3 || length > unsigned(w * 2 + 2)) return false;
			const auto* end = input + length;
			input += 2;
			unsigned x = 0;
			while (input < end)
			{
				const byte color = *input++;
				if (color)
				{
					if (x >= unsigned(w)) return false;
					pixels[size_t(y) * w + x++] = color;
				}
				else
				{
					if (input == end || !*input) return false;
					x += *input++;
					// The engine can encode a trailing transparent run one pixel
					// past the row. Match its width clipping, as for voxel caches.
					if (x > unsigned(w) && !(x == unsigned(w + 1) && input == end)) return false;
				}
			}
			if (x < unsigned(w)) return false;
		}
		return true;
	}

	SHPStruct* Scaled(SHPStruct* source, int frame, double scale)
	{
		if (!source) return nullptr;
		auto* file = source->GetData(); // native reference resolution / demand loading
		Key key {};
		if (!MakeKey(source, file, frame, scale, key))
		{
			Report("blocked", "frame-geometry", frame);
			return nullptr;
		}
		if (auto found = Lookup.find(key); found != Lookup.end())
		{
			Frames.splice(Frames.begin(), Frames, found->second);
			return reinterpret_cast<SHPStruct*>(found->second->Shape.data());
		}
		std::vector<byte> pixels;
		if (!Decode(file, frame, pixels))
		{
			Report("blocked", "frame-data", frame);
			return nullptr;
		}
		const size_t bytes = sizeof(SHPFile) + size_t(key.Width) * key.Height;
		while (!Frames.empty() && (Frames.size() >= MaxEntries || CacheBytes + bytes > CacheBudget))
		{
			CacheBytes -= Frames.back().Shape.size();
			Lookup.erase(Frames.back().Identity);
			Frames.pop_back();
		}
		Entry entry { key, std::vector<byte>(bytes, 0) };
		// Inline, one-frame, uncompressed indexed SHP. No engine destructor is
		// run on these owned bytes, and no shared source header is ever modified.
		auto* output = reinterpret_cast<SHPFile*>(entry.Shape.data());
		output->Width = short(key.CanvasWidth); output->Height = short(key.CanvasHeight); output->Frames = 1;
		auto& out = output->FirstFrame;
		out.Left = short(key.Left); out.Top = short(key.Top);
		out.Width = short(key.Width); out.Height = short(key.Height);
		out.Color = file->GetFrameHeader(frame).Color;
		out.Offset = sizeof(SHPFile);
		const int sw = file->GetFrameHeader(frame).Width, sh = file->GetFrameHeader(frame).Height;
		auto* dest = entry.Shape.data() + sizeof(SHPFile);
		for (int y = 0; y < key.Height; ++y)
		{
			const size_t row = size_t((int64_t(2 * y + 1) * sh) / (2 * key.Height)) * sw;
			for (int x = 0; x < key.Width; ++x)
				dest[size_t(y) * key.Width + x] = pixels[row + size_t((int64_t(2 * x + 1) * sw) / (2 * key.Width))];
		}
		Frames.push_front(std::move(entry));
		Lookup.emplace(key, Frames.begin());
		CacheBytes += bytes;
		Report("ready", "frame-built", frame);
		return reinterpret_cast<SHPStruct*>(Frames.front().Shape.data());
	}

	void Invalidate(SHPStruct* source)
	{
		for (auto it = Frames.begin(); it != Frames.end();)
		{
			if (it->Identity.Source == source)
			{
				CacheBytes -= it->Shape.size();
				Lookup.erase(it->Identity);
				it = Frames.erase(it);
			}
			else ++it;
		}
	}

	RectangleStruct* Dimensions(UnitClass* object, RectangleStruct* rect, DWORD native)
	{
		auto* result = reinterpret_cast<RectangleStruct*(__thiscall*)(UnitClass*, RectangleStruct*)>(native)(object, rect);
		const double scale = SHPScaling::Get(object);
		// Original bounds remain a useful conservative footprint for shrinking.
		// Add the full scaled canvas when enlarged, even if the native frame-0
		// bounds were culled before the enlarged edge entered the viewport.
		if (scale <= 1.0) return result;
		auto* image = object->GetImage();
		if (!image || !std::isfinite(scale) || image->Width * scale > 32767.0 || image->Height * scale > 32767.0) return result;
		const auto point = TacticalClass::Instance->CoordsToClient(object->GetRenderCoords()).first;
		const int w = int(std::ceil(image->Width * scale)), h = int(std::ceil(image->Height * scale));
		RectangleStruct scaled { point.X - w / 2, point.Y - h / 2, w, h };
		if (result->Width <= 0 || result->Height <= 0) *result = scaled;
		else
		{
			const int right = std::max(result->X + result->Width, scaled.X + scaled.Width);
			const int bottom = std::max(result->Y + result->Height, scaled.Y + scaled.Height);
			result->X = std::min(result->X, scaled.X); result->Y = std::min(result->Y, scaled.Y);
			result->Width = right - result->X; result->Height = bottom - result->Y;
		}
		return result;
	}
	RectangleStruct* __fastcall ShapeDimensions(UnitClass* object, void*, RectangleStruct* rect)
	{ return Dimensions(object, rect, 0x5F4730); }
	RectangleStruct* __fastcall ShapeRenderDimensions(UnitClass* object, void*, RectangleStruct* rect)
	{ return Dimensions(object, rect, 0x5F4870); }
}

void SHPScaling::SelectBody(UnitClass* object, SHPStruct* image)
{
	if (Current.Object == object) Current.Body = image;
}

void SHPScaling::Clear()
{
	Lookup.clear(); Frames.clear(); CacheBytes = 0;
	Current = {}; Contexts.clear(); Reports = 0;
}

void SHPScaling::ReportConfiguration()
{
	Debug::Log("SHPScale: revision=1 state=ready backend=indexed-native-blitter cache-mib=64 cache-frames=512 pid=%lu tick=%lu.\n", GetCurrentProcessId(), GetTickCount());
}

// UnitClass::DrawAsSHP has three native epilogues. Scope all of them, including
// Phobos's early turret return and Ares's manually drawn shadow inside it.
DEFINE_HOOK(0x73C5F0, UnitClass_DrawAsSHP_ScaleScope, 0x6)
{
	Contexts.push_back(Current);
	Current = {};
	auto* object = R->ECX<UnitClass*>();
	const double scale = SHPScaling::Get(object);
	if (scale != 1.0)
		Current = { object, nullptr, UnitTypeExt::Fetch(object->Type)->TurretShape, scale };
	return 0;
}

DEFINE_HOOK_AGAIN(0x73CE68, UnitClass_DrawAsSHP_ScaleScopeEnd, 0x6)
DEFINE_HOOK_AGAIN(0x73CEB7, UnitClass_DrawAsSHP_ScaleScopeEnd, 0x6)
DEFINE_HOOK(0x73CE04, UnitClass_DrawAsSHP_ScaleScopeEnd, 0x6)
{
	if (!Contexts.empty()) { Current = Contexts.back(); Contexts.pop_back(); }
	return 0;
}

// __fastcall: ECX=surface, EDX=palette, stack starts at SHP/frame/point/bounds.
// Only selected unit images inside DrawAsSHP are replaced; animations, pips,
// UI art and all gameplay state keep the original path and arguments.
DEFINE_HOOK(0x4AED70, CC_DrawShape_ScaledUnitFrame, 0x6)
{
	if (!Current.Object) return 0;
	auto* source = R->Stack<SHPStruct*>(0x4);
	if (!source || (source != Current.Body && source != Current.Turret)) return 0;
	auto* scaled = Scaled(source, R->Stack<int>(0x8), Current.Scale);
	if (!scaled) return 0;
	if (auto* zShape = R->Stack<SHPStruct*>(0x2C))
	{
		auto* scaledZ = Scaled(zShape, R->Stack<int>(0x30), Current.Scale);
		if (!scaledZ) return 0;
		R->Stack<SHPStruct*>(0x2C, scaledZ);
		R->Stack<int>(0x30, 0);
	}
	R->Stack<SHPStruct*>(0x4, scaled);
	R->Stack<int>(0x8, 0);
	return 0;
}

DEFINE_HOOK(0x69E100, SHPReference_Unload_ScaleCache, 0x7)
{
	if (!Frames.empty()) Invalidate(R->ECX<SHPStruct*>());
	return 0;
}

// Unit-only vtable slots; shared ObjectClass functions stay intact for all
// other object types. Native routines are called exactly once.
DEFINE_FUNCTION_JUMP(VTABLE, 0x7F5D98, ShapeDimensions);
DEFINE_FUNCTION_JUMP(VTABLE, 0x7F5D9C, ShapeRenderDimensions);
