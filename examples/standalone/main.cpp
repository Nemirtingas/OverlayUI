/*
 * Copyright (C) Nemirtingas
 * This file is part of the overlay ui project, distributed under the
 * GNU Lesser General Public License, version 3 or later.
 */
#include <OverlayUi/Svg.h>
#include <OverlayUi/UiHost.h>
#include <OverlayUi/UiQueue.h>
#include <memory>
#include <string>

// A renderer-free consumer: only the public UI API, no renderer.
// It also rasterizes a registered SVG with an element override (the feature needs LunaSVG, which the package finds through find_dependency).
int RasterizeSvg(OverlayUi::UiHost_t &host)
{
    const char *document = R"(<svg xmlns="http://www.w3.org/2000/svg" width="8" height="8"><rect id="box" width="8" height="8" fill="#0000ff"/></svg>)";
    if (!host.Svgs().Register("box", document).Ok())
        return 4;
    OverlayUi::SvgInstance_t instance(host.Svgs().Core(), "box");
    instance.SetOverrides({{"box", {"#ff0000", "", false, std::nullopt}}});
    const OverlayUi::SvgRasterResult_t raster = instance.Rasterize(8, 8);
    if (!raster.Result.Ok() || raster.Raster.Width != 8)
        return 5;
    const uint8_t *pixel = raster.Raster.Pixels->data() + (4 * 8 + 4) * 4;
    return pixel[0] == 255 && pixel[2] == 0 && pixel[3] == 255 ? 0 : 6;
}

int main()
{
    OverlayUi::UiQueue_t queue;
    auto frame = queue.EnterFrame();
    OverlayUi::UiHost_t host(queue);
    auto model           = std::make_shared<OverlayUi::ViewModel_t>();
    std::string greeting = "Standalone UI";
    model->Property("Greeting", &greeting);
    host.ViewModels().Register("Example", model);
    auto loaded = host.AddView("Example", R"({"Type":"Window","DataContext":"{Binding ViewModel=Example}","Content":{"Type":"Text","Text":"{Binding Greeting}"}})");
    if (!loaded.Ok())
        return 1;
    auto tree = host.DumpViewTree("Example");
    if (!tree || tree->Children.size() != 1)
        return 2;
    for (const auto &property : tree->Children[0].Properties)
    {
        if (property.Name == "Text" && property.Value.AsString() == greeting)
            return RasterizeSvg(host);
    }
    return 3;
}
