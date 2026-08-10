// SPDX-License-Identifier: MIT
#include "windowcolorscheme.h"

#include <KPluginFactory>

namespace WindowColorScheme
{

class Factory final : public KWin::PluginFactory
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID PluginFactory_iid FILE "metadata.json")
    Q_INTERFACES(KWin::PluginFactory)

public:
    std::unique_ptr<KWin::Plugin> create() const override
    {
        return std::make_unique<Plugin>();
    }
};

}

#include "main.moc"
