/**
 * @file session.cpp
 * @brief Umsetzung von Session.
 */
#include "session.h"

#include <QTimer>

Session::Session(Factory f, FrameSink s, QObject* parent) : QObject(parent), factory(std::move(f)), sink(std::move(s)), worker(new QObject) {
    worker->moveToThread(&thread);
    thread.setObjectName("Session");
    thread.start();
}

Session::~Session() {
    closing = true;
    // Als Letztes im Thread: Quelle schließen, danach endet er.
    QMetaObject::invokeMethod(worker, [this] {
        source.reset();
        worker->deleteLater();
        thread.quit();
    }, Qt::QueuedConnection);
    thread.wait();
}

void Session::close() {
    closing = true;
    QMetaObject::invokeMethod(worker, [this] {
        source.reset();
        emit closed();
    }, Qt::QueuedConnection);
}

void Session::post(std::function<void()> action) {
    QMetaObject::invokeMethod(worker, [this, action = std::move(action)] {
        if (closing) return;
        try {
            action();
        } catch (const std::exception& e) {  // sonst endet hier das ganze Programm
            emit failed(QString::fromUtf8(e.what()));
        }
    }, Qt::QueuedConnection);
}

void Session::open() {
    post([this] {
        try {
            source = factory();
        } catch (const std::exception& e) {
            emit openFailed(QString::fromUtf8(e.what()));
            return;
        }
        prepare(false);
        emit opened();
        startNow();
    });
}

void Session::start() { post([this] { startNow(); }); }
void Session::stop() { post([this] { stopNow(); }); }
void Session::run(std::function<void(FrameSource*)> action) {
    post([this, action = std::move(action)] { action(source.get()); });
}

void Session::startNow() {
    wanted = true;
    if (!source) return;  // startet nach dem Neuverbinden
    try {
        source->start(sink, [this](const std::string& text) { post([this, t = QString::fromStdString(text)] { lose(t); }); });
        emit runningChanged(true);
    } catch (const std::exception& e) {
        if (!source->reachable()) return lose(QString::fromUtf8(e.what()));
        wanted = false;
        emit runningChanged(false);
        emit failed(QString::fromUtf8(e.what()));
    }
}

void Session::whilePaused(const std::function<void()>& action) {
    const bool restart = wanted && source;
    try {
        if (restart) source->stop();
        action();
    } catch (...) {
        if (restart) startNow();
        throw;
    }
    if (restart) startNow();
}

void Session::checkConnection() {
    if (source && !source->reachable()) lose(tr("The camera does not respond"));
}

void Session::stopNow() {
    wanted = false;
    try {
        if (source) source->stop();
    } catch (const std::exception& e) {
        emit failed(QString::fromUtf8(e.what()));
    }
    emit runningChanged(false);
}

void Session::lose(const QString& text) {
    if (!source || lost) return;
    lost = true;
    emit connectionLost(text);
    source.reset();
    retry();
}

void Session::prepare(bool again) {
    if (!prepareAction) return;
    const bool start = std::exchange(wanted, false);  // whilePaused soll hier noch nichts starten
    try {
        prepareAction(*source, again);
    } catch (const std::exception&) {  // schon wieder weg, das zeigt sich gleich beim Start
    }
    wanted = start;
}

void Session::retry() {
    if (closing) return;
    try {
        source = factory();
    } catch (const std::exception&) {
        QTimer::singleShot(retryMs.load(), worker, [this] { retry(); });
        return;
    }
    prepare(true);
    lost = false;
    emit reconnected();
    if (wanted) startNow();
}
