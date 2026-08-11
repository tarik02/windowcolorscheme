// SPDX-License-Identifier: MIT
#pragma once

#include "kwin/plugin.h"

#include <QColor>
#include <QElapsedTimer>
#include <QHash>
#include <QPointer>
#include <QRect>
#include <QSize>
#include <QTimer>
#include <QUuid>

#include <epoxy/gl.h>

#include <optional>

namespace KWin
{
class Window;
class SurfaceItem;
class WorkspaceScene;
}

namespace WindowColorScheme
{

class Plugin final : public KWin::Plugin
{
    Q_OBJECT

public:
    Plugin();
    ~Plugin() override;

private:
    struct WindowState
    {
        QPointer<KWin::Window> window;
        qint64 lastSampleAt = -1;
        qint64 readyAt = 0;
        bool dirty = false;
    };

    void attachScene();
    void detachScene();
    void trackWindow(KWin::Window *window);
    void trackSurface(const QUuid &windowId, KWin::SurfaceItem *surface);
    void forgetWindow(const QUuid &id);
    void activateWindow(KWin::Window *window);
    void handleColorSchemeChanged(KWin::Window *window);
    void handleWindowStateChanged(KWin::Window *window);
    void handleWorkspaceVisibilityChanged();
    void handleSurfaceDamage(const QUuid &windowId, KWin::SurfaceItem *surface);
    void requestWindow(KWin::Window *window, int delayMilliseconds, bool prioritize);
    void armScheduler();
    void scheduleCompositorFrame();
    void processCompositorFrame();
    KWin::Window *nextWindow(qint64 now) const;
    qint64 nextCaptureAt() const;
    bool finishReadback();
    bool beginReadback(KWin::Window *window);
    std::optional<QRect> sampleGeometry(KWin::Window *window) const;
    void applyColor(KWin::Window *window, const QColor &color);
    void recordCaptureFailure(KWin::Window *window, const char *reason);
    void recordCaptureSuccess();
    QString palettePath(KWin::Window *window) const;
    void writePalette(const QString &path, const QColor &active) const;
    bool eligible(KWin::Window *window) const;
    bool sampleable(KWin::Window *window) const;
    int intervalFor(KWin::Window *window) const;
    void releaseGlResources();

    QPointer<KWin::Window> m_activeWindow;
    QPointer<KWin::Window> m_readbackWindow;
    QPointer<KWin::WorkspaceScene> m_scene;
    QTimer m_schedulerTimer;
    QElapsedTimer m_clock;
    QHash<QUuid, WindowState> m_windows;
    QHash<KWin::SurfaceItem *, QUuid> m_surfaces;
    QHash<QUuid, QColor> m_windowColors;
    QHash<QUuid, QString> m_palettePaths;
    QHash<QUuid, QString> m_originalSchemes;
    QHash<QUuid, QPointer<KWin::Window>> m_coloredWindows;

    GLuint m_pixelBuffer = 0;
    GLsync m_readbackFence = nullptr;
    qsizetype m_readbackBytes = 0;
    QSize m_readbackSize;
    qint64 m_lastCaptureAt = -1;
    qint64 m_lastCaptureFailureLogAt = -1;
    int m_consecutiveCaptureFailures = 0;

    int m_sampleWidth = 768;
    int m_sampleHeight = 3;
    int m_sampleOffsetY = 1;
    int m_activationDelay = 120;
    int m_minimumInterval = 400;
    int m_backgroundMinimumInterval = 1000;
    int m_globalMinimumInterval = 50;
    bool m_liveUpdates = true;
    bool m_backgroundUpdates = true;
    bool m_shuttingDown = false;
};

}
