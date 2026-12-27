#pragma once

#include "ThumbnailRendering/ThumbnailRenderer.h"

#include "SonyPadThumbnailRenderer.generated.h"

UCLASS()
class USonyPadThumbnailRenderer final : public UThumbnailRenderer
{
	GENERATED_BODY()

public:
	void GetThumbnailSize(UObject*, float Zoom, uint32& OutWidth, uint32& OutHeight) const override;
	[[nodiscard]] EThumbnailRenderFrequency GetThumbnailRenderFrequency(UObject* Object) const override;
	void Draw(UObject* Object, int32 X, int32 Y, uint32 Width, uint32 Height,
		FRenderTarget*, FCanvas* Canvas, bool bAdditionalViewFamily) override;
};

namespace SonyPad::Thumbnails
{
void Invalidate(UObject* Asset);
void Release(UPackage* Package);
void Reset();
}
