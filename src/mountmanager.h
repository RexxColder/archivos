#pragma once

#include <QHash>
#include <QObject>
#include <QString>
#include <QVariant>

#include <Solid/SolidNamespace>

class QTimer;

// Envoltorio asíncrono y no bloqueante sobre Solid::StorageAccess.
// Mantiene un Solid::Device vivo por operación en curso: la interfaz
// StorageAccess obtenida con Device::as<>() vive mientras viva alguna copia
// del Device, así que guardarla garantiza que podamos recibir setupDone /
// teardownDone sin punteros colgados.
class MountManager : public QObject
{
    Q_OBJECT
public:
    enum class State { Idle, Mounting, Unmounting };
    Q_ENUM(State)

    explicit MountManager(QObject *parent = nullptr);
    ~MountManager() override;

    // Inicia el montaje (Solid::StorageAccess::setup). Devuelve true si el
    // pedido se aceptó o si ya había un montaje en curso para ese UDI (dedupe:
    // no se llama setup() dos veces; la señal mountFinished llega una sola vez).
    // Devuelve false si se rechazó (UDI inválido, sin interfaz, busy con la
    // operación opuesta): en ese caso mountFinished(false, ...) se emite
    // igualmente, diferida al siguiente ciclo del event loop.
    bool mount(const QString &udi);

    // Análogo a mount() pero para desmontar (Solid::StorageAccess::teardown).
    bool unmount(const QString &udi);

    State state(const QString &udi) const;
    bool isBusy(const QString &udi) const;

    // Consultas de solo lectura (no montan ni desmontan nada).
    bool isMounted(const QString &udi) const;
    QString mountPathFor(const QString &udi) const;

signals:
    void busyChanged(const QString &udi, bool busy);
    void mountFinished(const QString &udi, bool ok, const QString &mountPath, const QString &errorString);
    void unmountFinished(const QString &udi, bool ok, const QString &errorString);

private:
    struct Active;
    enum class Op { Mount, Unmount };

    static QString translateError(Solid::ErrorType error, const QVariant &errorData, Op op);
    void handleSetupDone(const QString &udi, Solid::ErrorType error, const QVariant &data);
    void handleTeardownDone(const QString &udi, Solid::ErrorType error, const QVariant &data);
    void handleTimeout(const QString &udi);
    void completeMount(const QString &udi, bool ok, const QString &mountPath, const QString &errorString);
    void completeUnmount(const QString &udi, bool ok, const QString &errorString);
    void queueMountFailure(const QString &udi, const QString &errorString);
    void queueUnmountFailure(const QString &udi, const QString &errorString);

    QHash<QString, Active *> m_active;
};
