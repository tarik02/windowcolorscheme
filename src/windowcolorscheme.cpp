// SPDX-License-Identifier: MIT
#include "windowcolorscheme.h"

#include "colorutils.h"

#include "compositor.h"
#include "core/rendertarget.h"
#include "core/renderviewport.h"
#include "effect/effect.h"
#include "main.h"
#include "opengl/eglcontext.h"
#include "opengl/glframebuffer.h"
#include "opengl/gltexture.h"
#include "scene/decorationitem.h"
#include "scene/itemrenderer.h"
#include "scene/shadowitem.h"
#include "scene/surfaceitem.h"
#include "scene/surfaceitem_wayland.h"
#include "scene/windowitem.h"
#include "scene/workspacescene.h"
#include "wayland/surface.h"
#include "window.h"
#include "workspace.h"

#include <KConfigGroup>
#include <KSharedConfig>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QStandardPaths>

#include <algorithm>
#include <limits>
#include <type_traits>
#include <utility>

Q_LOGGING_CATEGORY(WINDOWCOLORSCHEME, "kwin_plugin_windowcolorscheme")

namespace WindowColorScheme
{
namespace
{

const QString s_paletteLinkName = QStringLiteral("windowcolorscheme-runtime");

KWin::WorkspaceScene *workspaceScene()
{
#ifdef WCS_SCENE_OWNED_BY_APPLICATION
    return KWin::kwinApp()->scene();
#else
    auto *compositor = KWin::Compositor::self();
    return compositor ? compositor->scene() : nullptr;
#endif
}

KWin::ItemRenderer *itemRenderer(const KWin::WorkspaceScene *scene)
{
#ifdef WCS_RENDERER_PER_DEVICE
    // KWin makes the context of the primary device current before preFrameRender.
    const auto *compositor = KWin::Compositor::self();
    auto *device = compositor ? compositor->primaryDevice() : nullptr;
    return device ? scene->renderer(device) : nullptr;
#else
    return scene->renderer();
#endif
}

KWin::EglContext *openglContext(const KWin::WorkspaceScene *scene)
{
#ifdef WCS_RENDERER_PER_DEVICE
    const auto *renderer = itemRenderer(scene);
    return renderer ? renderer->context() : nullptr;
#else
    return scene->openglContext();
#endif
}

// What the last frame of the surface changed, in buffer coordinates.
KWin::Region lastDamage(const KWin::SurfaceItem *surface)
{
#ifdef WCS_RENDERER_PER_DEVICE
    if (const auto *item = qobject_cast<const KWin::SurfaceItemWayland *>(surface); item && item->surface()) {
        return item->surface()->bufferDamage();
    }
    return KWin::Rect(QPoint(), surface->bufferSize());
#else
    return surface->damage();
#endif
}

// Rendering calls report failure since KWin 6.8, and returned nothing before.
template<typename Call>
bool succeeds(Call &&call)
{
    if constexpr (std::is_void_v<std::invoke_result_t<Call>>) {
        call();
        return true;
    } else {
        return call();
    }
}

QString paletteLinkPath()
{
    const QString configDirectory = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    return configDirectory.isEmpty() ? QString() : configDirectory + QLatin1Char('/') + s_paletteLinkName;
}

QString paletteFilePath(const QString &palette)
{
    if (QFileInfo(palette).isAbsolute()) {
        return palette;
    }
    const QString configDirectory = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    return configDirectory + QLatin1Char('/') + palette;
}

}

Plugin::Plugin()
{
    const auto config = KSharedConfig::openConfig(QStringLiteral("windowcolorschemerc"));
    const KConfigGroup general(config, QStringLiteral("General"));
    m_sampleWidth = std::clamp(general.readEntry("SampleWidth", m_sampleWidth), 16, 4096);
    m_sampleHeight = std::clamp(general.readEntry("SampleHeight", m_sampleHeight), 1, 32);
    m_sampleOffsetY = std::clamp(general.readEntry("SampleOffsetY", m_sampleOffsetY), 0, 64);
    m_activationDelay = std::clamp(general.readEntry("ActivationDelay", m_activationDelay), 0, 2000);
    m_minimumInterval = std::clamp(general.readEntry("MinimumInterval", m_minimumInterval), 50, 10000);
    m_backgroundMinimumInterval = std::clamp(general.readEntry("BackgroundMinimumInterval", m_backgroundMinimumInterval), 100, 60000);
    m_globalMinimumInterval = std::clamp(general.readEntry("GlobalMinimumInterval", m_globalMinimumInterval), 16, 10000);
    m_liveUpdates = general.readEntry("LiveUpdates", m_liveUpdates);
    m_backgroundUpdates = general.readEntry("BackgroundUpdates", m_backgroundUpdates);

    m_clock.start();
    m_schedulerTimer.setSingleShot(true);
    connect(&m_schedulerTimer, &QTimer::timeout, this, [this] {
        scheduleCompositorFrame();
    });

    auto *compositor = KWin::Compositor::self();
    if (compositor) {
        connect(compositor, &KWin::Compositor::aboutToToggleCompositing,
                this, &Plugin::detachScene);
        connect(compositor, &KWin::Compositor::compositingToggled, this, [this](bool active) {
            if (active) {
                attachScene();
            }
        });
    }

    auto *workspace = KWin::workspace();
    connect(workspace, &KWin::Workspace::windowAdded,
            this, &Plugin::trackWindow);
    connect(workspace, &KWin::Workspace::windowRemoved, this, [this](KWin::Window *window) {
        forgetWindow(window->internalId());
    });
    connect(workspace, &KWin::Workspace::windowActivated,
            this, &Plugin::activateWindow);
    connect(workspace, &KWin::Workspace::currentDesktopChanged, this, [this] {
        handleWorkspaceVisibilityChanged();
    });
    connect(workspace, &KWin::Workspace::currentActivityChanged,
            this, &Plugin::handleWorkspaceVisibilityChanged);
    connect(workspace, &KWin::Workspace::showingDesktopChanged, this, [this] {
        handleWorkspaceVisibilityChanged();
    });

    QTimer::singleShot(0, this, [this] {
        auto *workspace = KWin::workspace();
        m_activeWindow = workspace->activeWindow();
        for (KWin::Window *window : workspace->windows()) {
            trackWindow(window);
        }
        activateWindow(workspace->activeWindow());
    });

    attachScene();
    if (!m_scene) {
        qCDebug(WINDOWCOLORSCHEME) << "waiting for the workspace scene";
    }

    qCDebug(WINDOWCOLORSCHEME) << "loaded with strip" << m_sampleWidth << "x" << m_sampleHeight
                              << "active/background/global intervals" << m_minimumInterval
                              << m_backgroundMinimumInterval << m_globalMinimumInterval << "ms";
}

Plugin::~Plugin()
{
    m_shuttingDown = true;
    for (auto iterator = m_coloredWindows.cbegin(); iterator != m_coloredWindows.cend(); ++iterator) {
        KWin::Window *window = iterator.value();
        const QString palette = m_palettePaths.value(iterator.key());
        if (window && window->colorScheme() == palette) {
            window->setColorScheme(m_originalSchemes.value(iterator.key()));
        }
    }
    for (const QString &path : std::as_const(m_palettePaths)) {
        QFile::remove(paletteFilePath(path));
    }
    QFile::remove(paletteLinkPath());

    releaseGlResources();
}

void Plugin::attachScene()
{
    KWin::WorkspaceScene *scene = workspaceScene();
    if (!scene || scene == m_scene) {
        return;
    }

    m_scene = scene;
    connect(m_scene, &KWin::WorkspaceScene::preFrameRender,
            this, &Plugin::processCompositorFrame);
    armScheduler();
    qCDebug(WINDOWCOLORSCHEME) << "attached to the workspace scene";
}

void Plugin::detachScene()
{
    if (!m_scene) {
        return;
    }

    m_schedulerTimer.stop();
    disconnect(m_scene, &KWin::WorkspaceScene::preFrameRender,
               this, &Plugin::processCompositorFrame);
    releaseGlResources();
    m_readbackWindow = nullptr;
    m_scene = nullptr;
}

bool Plugin::eligible(KWin::Window *window) const
{
    return window
        && !window->isDeleted()
        && window->isNormalWindow()
        && window->isDecorated()
        && window->windowItem()
        && window->windowItem()->surfaceItem();
}

bool Plugin::sampleable(KWin::Window *window) const
{
    return eligible(window)
        && window->windowItem()->isVisible()
        && window->windowItem()->hasVisibleContents();
}

int Plugin::intervalFor(KWin::Window *window) const
{
    return window == m_activeWindow ? m_minimumInterval : m_backgroundMinimumInterval;
}

void Plugin::trackWindow(KWin::Window *window)
{
    if (!window || window->isDeleted()) {
        return;
    }

    const QUuid id = window->internalId();
    if (m_windows.contains(id)) {
        return;
    }

    WindowState state;
    state.window = window;
    m_windows.insert(id, state);

    KWin::WindowItem *windowItem = window->windowItem();
    if (m_liveUpdates && windowItem && windowItem->surfaceItem()) {
        trackSurface(id, windowItem->surfaceItem());
    }

    connect(window, &KWin::Window::surfaceChanged, this, [this, id] {
        const auto iterator = m_windows.constFind(id);
        if (iterator == m_windows.cend() || !iterator->window || !iterator->window->windowItem()) {
            return;
        }
        if (m_liveUpdates) {
            trackSurface(id, iterator->window->windowItem()->surfaceItem());
        }
        handleWindowStateChanged(iterator->window);
    });

    auto stateChanged = [this, window] {
        handleWindowStateChanged(window);
    };
    connect(window, &KWin::Window::minimizedChanged, this, stateChanged);
    connect(window, &KWin::Window::hiddenChanged, this, stateChanged);
    connect(window, &KWin::Window::hiddenByShowDesktopChanged, this, stateChanged);
    connect(window, &KWin::Window::readyForPaintingChanged, this, stateChanged);
    connect(window, &KWin::Window::desktopsChanged, this, stateChanged);
    connect(window, &KWin::Window::activitiesChanged, this, stateChanged);
    connect(window, &KWin::Window::decorationChanged, this, stateChanged);
    connect(window, &KWin::Window::colorSchemeChanged, this, [this, window] {
        handleColorSchemeChanged(window);
    });
    if (windowItem) {
        connect(windowItem, &KWin::Item::visibleChanged, this, stateChanged);
    }
    connect(window, &QObject::destroyed, this, [this, id] {
        forgetWindow(id);
    });

    if (window == m_activeWindow || m_backgroundUpdates) {
        requestWindow(window, m_activationDelay, true);
    }
    armScheduler();
}

void Plugin::trackSurface(const QUuid &windowId, KWin::SurfaceItem *surface)
{
    if (!surface || m_surfaces.contains(surface)) {
        return;
    }

    m_surfaces.insert(surface, windowId);
    connect(surface, &KWin::SurfaceItem::damaged, this, [this, windowId, surface] {
        handleSurfaceDamage(windowId, surface);
    });
    connect(surface, &KWin::Item::childAdded, this, [this, windowId](KWin::Item *item) {
        if (auto *childSurface = qobject_cast<KWin::SurfaceItem *>(item)) {
            trackSurface(windowId, childSurface);
        }
    });
    connect(surface, &QObject::destroyed, this, [this, surface] {
        m_surfaces.remove(surface);
    });

    for (KWin::Item *item : surface->childItems()) {
        if (auto *childSurface = qobject_cast<KWin::SurfaceItem *>(item)) {
            trackSurface(windowId, childSurface);
        }
    }
}

void Plugin::forgetWindow(const QUuid &id)
{
    const auto iterator = m_windows.find(id);
    KWin::Window *window = iterator != m_windows.end() ? iterator->window.data() : nullptr;
    if (window == m_activeWindow) {
        m_activeWindow = nullptr;
    }
    if (window == m_readbackWindow) {
        m_readbackWindow = nullptr;
    }
    for (auto iterator = m_surfaces.begin(); iterator != m_surfaces.end();) {
        if (iterator.value() == id) {
            disconnect(iterator.key(), nullptr, this, nullptr);
            iterator = m_surfaces.erase(iterator);
        } else {
            ++iterator;
        }
    }
    m_windows.remove(id);
    m_windowColors.remove(id);
    m_originalSchemes.remove(id);
    m_coloredWindows.remove(id);
    QFile::remove(paletteFilePath(m_palettePaths.take(id)));
    armScheduler();
}

void Plugin::activateWindow(KWin::Window *window)
{
    m_activeWindow = window;
    if (!window) {
        armScheduler();
        return;
    }

    trackWindow(window);
    requestWindow(window, m_activationDelay, true);
    armScheduler();
}

void Plugin::handleColorSchemeChanged(KWin::Window *window)
{
    if (m_shuttingDown || !window) {
        return;
    }

    const QUuid id = window->internalId();
    const QString path = m_palettePaths.value(id);
    if (path.isEmpty() || window->colorScheme() == path) {
        return;
    }

    const QString underlyingScheme = window->colorScheme();
    m_originalSchemes.insert(id, underlyingScheme);
    qCInfo(WINDOWCOLORSCHEME) << "reapplying palette for" << window->resourceClass()
                              << "after color scheme changed to" << underlyingScheme;
    window->setColorScheme(path);
}

void Plugin::handleWindowStateChanged(KWin::Window *window)
{
    if (!window || !m_windows.contains(window->internalId())) {
        return;
    }
    if (!m_windowColors.contains(window->internalId())) {
        requestWindow(window, m_activationDelay, true);
    }
    armScheduler();
}

void Plugin::handleWorkspaceVisibilityChanged()
{
    for (auto iterator = m_windows.begin(); iterator != m_windows.end(); ++iterator) {
        KWin::Window *window = iterator->window;
        if (window && !m_windowColors.contains(iterator.key())) {
            requestWindow(window, m_activationDelay, true);
        }
    }
    armScheduler();
}

void Plugin::handleSurfaceDamage(const QUuid &windowId, KWin::SurfaceItem *surface)
{
    const auto iterator = m_windows.constFind(windowId);
    if (iterator == m_windows.cend() || !iterator->window || !surface) {
        return;
    }
    KWin::Window *window = iterator->window;
    if (window != m_activeWindow && !m_backgroundUpdates) {
        return;
    }

    const auto geometry = sampleGeometry(window);
    if (!geometry) {
        return;
    }
    const KWin::RectF localDamage(
        surface->mapFromBuffer(lastDamage(surface)).boundingRect());
    const KWin::RectF sceneDamage = surface->mapToScene(localDamage);
    if (!sceneDamage.intersects(KWin::RectF(*geometry))) {
        return;
    }

    const qint64 now = m_clock.elapsed();
    const qint64 earliest = iterator->lastSampleAt < 0
        ? now
        : iterator->lastSampleAt + intervalFor(window);
    requestWindow(window, int(std::max<qint64>(0, earliest - now)), false);
    armScheduler();
}

void Plugin::requestWindow(KWin::Window *window, int delayMilliseconds, bool prioritize)
{
    if (!window) {
        return;
    }

    auto iterator = m_windows.find(window->internalId());
    if (iterator == m_windows.end()) {
        return;
    }

    const qint64 readyAt = m_clock.elapsed() + std::max(0, delayMilliseconds);
    if (!iterator->dirty) {
        iterator->dirty = true;
        iterator->readyAt = readyAt;
    } else if (prioritize) {
        iterator->readyAt = std::min(iterator->readyAt, readyAt);
    }
}

qint64 Plugin::nextCaptureAt() const
{
    qint64 result = -1;
    const qint64 globalReadyAt = m_lastCaptureAt < 0 ? 0 : m_lastCaptureAt + m_globalMinimumInterval;
    for (auto iterator = m_windows.cbegin(); iterator != m_windows.cend(); ++iterator) {
        if (!iterator->dirty || !sampleable(iterator->window)) {
            continue;
        }
        const qint64 readyAt = std::max(iterator->readyAt, globalReadyAt);
        result = result < 0 ? readyAt : std::min(result, readyAt);
    }
    return result;
}

KWin::Window *Plugin::nextWindow(qint64 now) const
{
    const qint64 globalReadyAt = m_lastCaptureAt < 0 ? 0 : m_lastCaptureAt + m_globalMinimumInterval;
    if (globalReadyAt > now) {
        return nullptr;
    }

    if (m_activeWindow) {
        const auto active = m_windows.constFind(m_activeWindow->internalId());
        if (active != m_windows.cend() && active->dirty && active->readyAt <= now && sampleable(active->window)) {
            return active->window;
        }
    }

    KWin::Window *best = nullptr;
    qint64 bestReadyAt = 0;
    for (auto iterator = m_windows.cbegin(); iterator != m_windows.cend(); ++iterator) {
        if (!iterator->dirty || iterator->readyAt > now || !sampleable(iterator->window)) {
            continue;
        }
        if (!best || iterator->readyAt < bestReadyAt) {
            best = iterator->window;
            bestReadyAt = iterator->readyAt;
        }
    }
    return best;
}

void Plugin::armScheduler()
{
    if (!m_scene || m_readbackFence) {
        m_schedulerTimer.stop();
        return;
    }

    const qint64 captureAt = nextCaptureAt();
    if (captureAt < 0) {
        m_schedulerTimer.stop();
        return;
    }

    const int delay = int(std::min<qint64>(std::max<qint64>(0, captureAt - m_clock.elapsed()), std::numeric_limits<int>::max()));
    if (!m_schedulerTimer.isActive() || m_schedulerTimer.remainingTime() > delay) {
        m_schedulerTimer.start(delay);
    }
}

void Plugin::scheduleCompositorFrame()
{
    if (!m_scene) {
        m_schedulerTimer.stop();
        return;
    }

    KWin::Window *window = m_readbackWindow ? m_readbackWindow.data() : nextWindow(m_clock.elapsed());
    if (window && window->windowItem()) {
        window->windowItem()->scheduleFrame();
    } else {
        armScheduler();
    }
}

void Plugin::processCompositorFrame()
{
    if (m_readbackFence && !finishReadback()) {
        QTimer::singleShot(0, this, &Plugin::scheduleCompositorFrame);
        return;
    }

    const qint64 now = m_clock.elapsed();
    KWin::Window *window = nextWindow(now);
    if (!window) {
        armScheduler();
        return;
    }

    m_schedulerTimer.stop();
    const QUuid id = window->internalId();
    auto state = m_windows.find(id);
    if (state == m_windows.end()) {
        armScheduler();
        return;
    }
    state->dirty = false;

    if (beginReadback(window)) {
        m_lastCaptureAt = now;
        state = m_windows.find(id);
        if (state != m_windows.end()) {
            state->lastSampleAt = now;
            if (state->dirty) {
                state->readyAt = std::max(state->readyAt, now + intervalFor(state->window));
            }
        }
        QTimer::singleShot(0, this, &Plugin::scheduleCompositorFrame);
    } else {
        armScheduler();
    }
}

bool Plugin::beginReadback(KWin::Window *window)
{
    if (!m_scene || !openglContext(m_scene)) {
        recordCaptureFailure(window, "OpenGL context is unavailable");
        return false;
    }

    const auto geometry = sampleGeometry(window);
    if (!geometry) {
        return false;
    }
    const QRect sampleGeometry = *geometry;

    auto texture = KWin::GLTexture::allocate(GL_RGBA8, sampleGeometry.size());
    if (!texture) {
        recordCaptureFailure(window, "sample texture allocation failed");
        return false;
    }

    KWin::GLFramebuffer framebuffer(texture.get());
    if (!framebuffer.valid()) {
        recordCaptureFailure(window, "sample framebuffer allocation failed");
        return false;
    }

    KWin::RenderTarget renderTarget(&framebuffer);
    KWin::RenderViewport viewport(sampleGeometry, 1.0, renderTarget, QPoint());
    auto *renderer = itemRenderer(m_scene);
    auto *windowItem = window->windowItem();
    if (!renderer || !windowItem) {
        recordCaptureFailure(window, "renderer or window item is unavailable");
        return false;
    }

    if (!succeeds([&] {
            return renderer->beginFrame(renderTarget, viewport);
        })) {
        recordCaptureFailure(window, "sample frame could not be started");
        return false;
    }
    glClearColor(0.0, 0.0, 0.0, 0.0);
    glClear(GL_COLOR_BUFFER_BIT);
    const bool rendered = succeeds([&] {
        return renderer->renderItem(
            renderTarget,
            viewport,
            windowItem,
            KWin::Scene::PAINT_WINDOW_TRANSFORMED,
            KWin::Region::infinite(),
            KWin::WindowPaintData{},
            [windowItem](KWin::Item *item) {
                return item == windowItem->decorationItem() || item == windowItem->shadowItem();
            },
            {});
    });
    if (!rendered) {
        recordCaptureFailure(window, "window could not be rendered");
        return false;
    }
    renderer->endFrame();

    const int width = sampleGeometry.width();
    const int height = sampleGeometry.height();
    const qsizetype byteCount = qsizetype(width) * height * 4;
    if (!m_pixelBuffer) {
        glGenBuffers(1, &m_pixelBuffer);
    }

    KWin::GLFramebuffer::pushFramebuffer(&framebuffer);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, m_pixelBuffer);
    glBufferData(GL_PIXEL_PACK_BUFFER, byteCount, nullptr, GL_STREAM_READ);
    glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    KWin::GLFramebuffer::popFramebuffer();

    m_readbackFence = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    glFlush();
    if (!m_readbackFence) {
        recordCaptureFailure(window, "sample readback fence creation failed");
        m_readbackBytes = 0;
        m_readbackSize = {};
        m_readbackWindow = nullptr;
        return false;
    }
    m_readbackBytes = byteCount;
    m_readbackSize = sampleGeometry.size();
    m_readbackWindow = window;
    return true;
}

std::optional<QRect> Plugin::sampleGeometry(KWin::Window *window) const
{
    if (!window) {
        return std::nullopt;
    }

    const QRect client = window->clientGeometry().toAlignedRect();
    const int availableHeight = client.height() - m_sampleOffsetY;
    const int height = std::min(m_sampleHeight, availableHeight);
    const int horizontalMargin = std::min(8, client.width() / 8);
    const int availableWidth = client.width() - horizontalMargin * 2;
    const int width = std::min(m_sampleWidth, availableWidth);
    if (width <= 0 || height <= 0) {
        return std::nullopt;
    }

    const int x = client.x() + (client.width() - width) / 2;
    const int y = client.y() + m_sampleOffsetY;
    return QRect(x, y, width, height);
}

bool Plugin::finishReadback()
{
    const GLenum status = glClientWaitSync(m_readbackFence, 0, 0);
    if (status == GL_TIMEOUT_EXPIRED) {
        return false;
    }

    glDeleteSync(m_readbackFence);
    m_readbackFence = nullptr;

    if (status == GL_WAIT_FAILED) {
        recordCaptureFailure(m_readbackWindow, "sample readback fence wait failed");
        m_readbackWindow = nullptr;
        return true;
    }

    glBindBuffer(GL_PIXEL_PACK_BUFFER, m_pixelBuffer);
    const auto *pixels = static_cast<const unsigned char *>(
        glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, m_readbackBytes, GL_MAP_READ_BIT));
    if (!pixels) {
        recordCaptureFailure(m_readbackWindow, "sample readback mapping failed");
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        m_readbackWindow = nullptr;
        return true;
    }

    const QColor color = dominantColor(pixels, std::size_t(m_readbackSize.width()) * m_readbackSize.height());
    glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);

    if (m_readbackWindow && color.isValid()) {
        applyColor(m_readbackWindow, color);
    }
    recordCaptureSuccess();
    m_readbackWindow = nullptr;
    return true;
}

void Plugin::recordCaptureFailure(KWin::Window *window, const char *reason)
{
    ++m_consecutiveCaptureFailures;
    const qint64 now = m_clock.elapsed();
    if (m_consecutiveCaptureFailures > 1
        && m_lastCaptureFailureLogAt >= 0
        && now - m_lastCaptureFailureLogAt < 10000) {
        return;
    }

    m_lastCaptureFailureLogAt = now;
    if (window) {
        qCWarning(WINDOWCOLORSCHEME) << "capture failed for" << window->resourceClass()
                                     << reason << "after" << m_consecutiveCaptureFailures
                                     << "consecutive failure(s)";
    } else {
        qCWarning(WINDOWCOLORSCHEME) << "capture failed for an unavailable window"
                                     << reason << "after" << m_consecutiveCaptureFailures
                                     << "consecutive failure(s)";
    }
}

void Plugin::recordCaptureSuccess()
{
    if (m_consecutiveCaptureFailures == 0) {
        return;
    }

    qCInfo(WINDOWCOLORSCHEME) << "capture recovered after"
                              << m_consecutiveCaptureFailures << "failure(s)";
    m_consecutiveCaptureFailures = 0;
    m_lastCaptureFailureLogAt = -1;
}

QString Plugin::palettePath(KWin::Window *window) const
{
    QString base = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (base.isEmpty()) {
        base = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    }
    const QString directory = base + QStringLiteral("/windowcolorscheme");
    QDir().mkpath(directory);

    // KConfigWatcher only supports relative config names. Point one relative
    // config directory at the runtime directory so palette writes stay in
    // tmpfs while KWin can refresh an existing DecorationPalette in place.
    const QString linkPath = paletteLinkPath();
    QFileInfo linkInfo(linkPath);
    if (linkInfo.isSymLink() && linkInfo.symLinkTarget() != directory) {
        QFile::remove(linkPath);
        linkInfo.refresh();
    }
    if (!linkInfo.exists() && !linkInfo.isSymLink()) {
        QFile::link(directory, linkPath);
        linkInfo.refresh();
    }

    const QString fileName = window->internalId().toString(QUuid::WithoutBraces) + QStringLiteral(".colors");
    if (linkInfo.isSymLink() && linkInfo.symLinkTarget() == directory) {
        return s_paletteLinkName + QLatin1Char('/') + fileName;
    }

    qCWarning(WINDOWCOLORSCHEME) << "failed to create runtime palette link; using an absolute path";
    return directory + QLatin1Char('/') + fileName;
}

void Plugin::applyColor(KWin::Window *window, const QColor &color)
{
    const QUuid id = window->internalId();
    QString path = m_palettePaths.value(id);
    if (path.isEmpty()) {
        path = palettePath(window);
        m_palettePaths.insert(id, path);
        m_originalSchemes.insert(id, window->colorScheme());
        m_coloredWindows.insert(id, window);
    } else if (window->colorScheme() != path) {
        // Preserve a palette set by the client or a rule while the plugin is
        // active, so unloading restores the latest underlying preference.
        m_originalSchemes.insert(id, window->colorScheme());
    }

    if (colorsAreClose(m_windowColors.value(id), color)) {
        if (window->colorScheme() != path) {
            window->setColorScheme(path);
        }
        return;
    }

    writePalette(path, color);
    m_windowColors.insert(id, color);

    if (window->colorScheme() != path) {
        window->setColorScheme(path);
    }

    qCDebug(WINDOWCOLORSCHEME) << "sampled" << window->resourceClass() << color;
}

void Plugin::writePalette(const QString &path, const QColor &active) const
{
    const QColor activeForeground = contrastingForeground(active);
    const QColor inactiveText = inactiveForeground(active);

    const auto config = KSharedConfig::openConfig(path, KConfig::SimpleConfig);
    config->deleteGroup(QStringLiteral("Colors:Header"));
    config->deleteGroup(QStringLiteral("General"));

    KConfigGroup general(config, QStringLiteral("General"));
    general.writeEntry("Name", QStringLiteral("Window Color Scheme"), KConfigBase::Notify);

    auto writeHeader = [](KConfigGroup &group, const QColor &background, const QColor &foreground) {
        group.writeEntry("BackgroundNormal", background, KConfigBase::Notify);
        group.writeEntry("BackgroundAlternate", background, KConfigBase::Notify);
        group.writeEntry("ForegroundNormal", foreground, KConfigBase::Notify);
        group.writeEntry("ForegroundInactive", foreground, KConfigBase::Notify);
        group.writeEntry("ForegroundActive", foreground, KConfigBase::Notify);
        group.writeEntry("ForegroundLink", foreground, KConfigBase::Notify);
        group.writeEntry("ForegroundVisited", foreground, KConfigBase::Notify);
        group.writeEntry("ForegroundNegative", foreground, KConfigBase::Notify);
        group.writeEntry("ForegroundNeutral", foreground, KConfigBase::Notify);
        group.writeEntry("ForegroundPositive", foreground, KConfigBase::Notify);
        group.writeEntry("DecorationFocus", foreground, KConfigBase::Notify);
        group.writeEntry("DecorationHover", foreground, KConfigBase::Notify);
    };

    KConfigGroup header(config, QStringLiteral("Colors:Header"));
    writeHeader(header, active, activeForeground);
    KConfigGroup inactiveHeader(&header, QStringLiteral("Inactive"));
    writeHeader(inactiveHeader, active, inactiveText);
    config->sync();
}

void Plugin::releaseGlResources()
{
    auto *context = m_scene ? openglContext(m_scene) : nullptr;
    if (!context || !context->makeCurrent()) {
        // If the scene or its context has already gone away, the context owns
        // and will release these objects. Calling GL without it would be unsafe.
        m_readbackFence = nullptr;
        m_pixelBuffer = 0;
        return;
    }

    if (m_readbackFence) {
        glDeleteSync(m_readbackFence);
        m_readbackFence = nullptr;
    }
    if (m_pixelBuffer) {
        glDeleteBuffers(1, &m_pixelBuffer);
        m_pixelBuffer = 0;
    }
}

}
