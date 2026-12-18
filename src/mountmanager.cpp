#include "mountmanager.h"

#include <QMetaObject>
#include <QPointer>
#include <QTimer>
#include <QVariantMap>

#include <Solid/Device>
#include <Solid/StorageAccess>

namespace {

// Tiempo máximo de espera defensivo. Es generoso a propósito: el diálogo de
// polkit lo puede tener abierto el usuario un buen rato.
constexpr int kOperationTimeoutMs = 120000;
constexpr int kMaxDetailChars = 180;

QString collapseWhitespace(QString s)
{
    s.replace(QLatin1Char('\n'), QLatin1Char(' '));
    s.replace(QLatin1Char('\r'), QLatin1Char(' '));
    s.replace(QLatin1Char('\t'), QLatin1Char(' '));
    s = s.simplified();
    if (s.size() > kMaxDetailChars)
        s = s.left(kMaxDetailChars - 1) + QChar(0x2026);
    return s;
}

QString detailFromData(const QVariant &data)
{
    if (!data.isValid() || data.isNull())
        return QString();
    switch (data.typeId()) {
    case QMetaType::QString:
        return collapseWhitespace(data.toString());
    case QMetaType::QByteArray:
        return collapseWhitespace(QString::fromUtf8(data.toByteArray()));
    case QMetaType::QStringList:
        return collapseWhitespace(data.toStringList().join(QStringLiteral("; ")));
    default:
        break;
    }
    if (data.typeId() == QMetaType::QVariantMap) {
        const QVariantMap map = data.toMap();
        for (const char *key : {"message", "error", "name", "detail"}) {
            const QVariant v = map.value(QLatin1String(key));
            if (v.isValid()) {
                const QString s = collapseWhitespace(v.toString());
                if (!s.isEmpty())
                    return s;
            }
        }
    }
    return collapseWhitespace(data.toString());
}

bool looksLikeDbusName(const QString &s)
{
    return s.startsWith(QLatin1String("org.freedesktop.")) && !s.contains(QLatin1Char(' '));
}

} // namespace

struct MountManager::Active {
    State state = State::Idle;
    // Copia del Device que mantiene viva la interfaz `access`.
    Solid::Device device;
    Solid::StorageAccess *access = nullptr;
    QPointer<QTimer> timer;

    ~Active()
    {
        if (connection)
            QObject::disconnect(connection);
        if (timer) {
            timer->stop();
            timer->deleteLater();
        }
    }

    QMetaObject::Connection connection;
};

MountManager::MountManager(QObject *parent)
    : QObject(parent)
{
}

MountManager::~MountManager()
{
    const QHash<QString, Active *> active = m_active;
    m_active.clear();
    for (Active *act : active)
        delete act;
}

QString MountManager::translateError(Solid::ErrorType error, const QVariant &errorData, Op op)
{
    const bool mounting = op == Op::Mount;
    const QString verb = mounting ? QStringLiteral("montar") : QStringLiteral("desmontar");
    const QString detail = detailFromData(errorData);
    const QString key = detail.toLower();

    const auto cancelled = [mounting]() {
        return mounting ? QStringLiteral("Se canceló la autorización para montar la unidad.")
                        : QStringLiteral("Se canceló la autorización para desmontar la unidad.");
    };
    const auto unauthorized = [&verb]() {
        return QStringLiteral("No tenés permiso para %1 esta unidad (hace falta autorización de administrador).").arg(verb);
    };
    const auto busy = [mounting]() {
        return mounting ? QStringLiteral("No se pudo montar la unidad porque el dispositivo está ocupado.")
                        : QStringLiteral("No se pudo desmontar la unidad porque está ocupada (puede haber archivos abiertos o programas usándola).");
    };

    // Primero los nombres de error de UDisks2 / polkit que suelen venir en errorData.
    if (key.contains(QLatin1String("notauthorizeddismissed")) || key.contains(QLatin1String("usercanceled")))
        return cancelled();
    if (key.contains(QLatin1String("notauthorized")) || key.contains(QLatin1String("policykit"))
        || key.contains(QLatin1String("unauthorized")) || error == Solid::UnauthorizedOperation)
        return unauthorized();
    if (key.contains(QLatin1String("alreadycancelled")) || key.contains(QLatin1String("cancelled"))
        || key.contains(QLatin1String("canceled")) || error == Solid::UserCanceled)
        return cancelled();
    if (key.contains(QLatin1String("alreadymounted")))
        return QStringLiteral("La unidad ya está montada.");
    if (key.contains(QLatin1String("alreadyunmounting")))
        return QStringLiteral("La unidad ya se está desmontando.");
    if (key.contains(QLatin1String("notmounted")))
        return QStringLiteral("La unidad no está montada.");
    if (key.contains(QLatin1String("mountedbyotheruser")))
        return QStringLiteral("La unidad está montada por otro usuario.");
    if (key.contains(QLatin1String("devicebusy")) || key.contains(QLatin1String("busy"))
        || error == Solid::DeviceBusy)
        return busy();
    if (key.contains(QLatin1String("notsupported")))
        return QStringLiteral("Este dispositivo no se puede %1 desde acá.").arg(verb);
    if (key.contains(QLatin1String("optionnotpermitted")))
        return QStringLiteral("El sistema de archivos no admite esas opciones de montaje.");
    if (key.contains(QLatin1String("wouldwakeup")))
        return QStringLiteral("El dispositivo está suspendido y no se puede montar ahora.");
    if (key.contains(QLatin1String("timedout")) || key.contains(QLatin1String("timeout")))
        return QStringLiteral("La operación tardó demasiado y se canceló.");
    if (key.contains(QLatin1String("missingdriver")) || error == Solid::MissingDriver)
        return QStringLiteral("Falta un controlador para este sistema de archivos.");
    if (key.contains(QLatin1String("invalidoption")) || error == Solid::InvalidOption)
        return QStringLiteral("El sistema de archivos no admite las opciones de %1 o no es válido.").arg(verb);

    auto withDetail = [&](const QString &base) {
        if (detail.isEmpty() || looksLikeDbusName(detail))
            return base;
        return base + QStringLiteral(" Detalle: ") + detail;
    };

    if (key.contains(QLatin1String("failed")) || error == Solid::OperationFailed)
        return withDetail(QStringLiteral("No se pudo %1 la unidad.").arg(verb));
    if (error == Solid::NoError)
        return QString();
    return withDetail(QStringLiteral("No se pudo %1 la unidad.").arg(verb));
}

bool MountManager::mount(const QString &udi)
{
    const QString id = udi.trimmed();
    if (Active *act = m_active.value(id)) {
        if (act->state == State::Mounting)
            return true; // dedupe: ya hay un montaje en curso, no se llama setup() de nuevo
        queueMountFailure(id, QStringLiteral("La unidad se está desmontando; esperá a que termine y probá de nuevo."));
        return false;
    }
    if (id.isEmpty()) {
        queueMountFailure(udi, QStringLiteral("Identificador de dispositivo inválido."));
        return false;
    }

    Solid::Device dev(id);
    if (!dev.isValid()) {
        queueMountFailure(id, QStringLiteral("No se encontró el dispositivo; puede haberse desconectado."));
        return false;
    }
    Solid::StorageAccess *access = dev.as<Solid::StorageAccess>();
    if (!access) {
        queueMountFailure(id, QStringLiteral("Este dispositivo no permite montarse desde acá."));
        return false;
    }

    auto *act = new Active;
    act->state = State::Mounting;
    act->device = dev;
    act->access = access;

    // Ya estaba montado (snapshot viejo): completar como éxito sin llamar setup().
    if (access->isAccessible() && !access->filePath().isEmpty()) {
        const QString path = access->filePath();
        m_active.insert(id, act);
        Q_EMIT busyChanged(id, true);
        QTimer::singleShot(0, this, [this, id, path]() {
            Active *a = m_active.value(id);
            if (!a || a->state != State::Mounting)
                return;
            completeMount(id, true, path, QString());
        });
        return true;
    }

    act->timer = new QTimer(this);
    act->timer->setSingleShot(true);
    act->timer->setInterval(kOperationTimeoutMs);
    connect(act->timer, &QTimer::timeout, this, [this, id]() { handleTimeout(id); });

    m_active.insert(id, act);
    Q_EMIT busyChanged(id, true);

    // La señal se procesa diferida: así setup() ya terminó de ejecutarse cuando
    // completamos y destruimos el Active (que libera el Solid::Device y la interfaz).
    act->connection = connect(access, &Solid::StorageAccess::setupDone, this,
                              [this, id](Solid::ErrorType error, const QVariant &data, const QString &sigUdi) {
                                  if (!sigUdi.isEmpty() && sigUdi != id)
                                      return;
                                  QMetaObject::invokeMethod(
                                      this,
                                      [this, id, error, data]() { handleSetupDone(id, error, data); },
                                      Qt::QueuedConnection);
                              });
    act->timer->start();

    if (!access->setup()) {
        QTimer::singleShot(0, this, [this, id]() {
            Active *a = m_active.value(id);
            if (!a || a->state != State::Mounting)
                return;
            completeMount(id, false, QString(), QStringLiteral("Este dispositivo no permite montarse desde acá."));
        });
    }
    return true;
}

bool MountManager::unmount(const QString &udi)
{
    const QString id = udi.trimmed();
    if (Active *act = m_active.value(id)) {
        if (act->state == State::Unmounting)
            return true; // dedupe
        queueUnmountFailure(id, QStringLiteral("La unidad se está montando; esperá a que termine y probá de nuevo."));
        return false;
    }
    if (id.isEmpty()) {
        queueUnmountFailure(udi, QStringLiteral("Identificador de dispositivo inválido."));
        return false;
    }

    Solid::Device dev(id);
    if (!dev.isValid()) {
        queueUnmountFailure(id, QStringLiteral("No se encontró el dispositivo; puede haberse desconectado."));
        return false;
    }
    Solid::StorageAccess *access = dev.as<Solid::StorageAccess>();
    if (!access) {
        queueUnmountFailure(id, QStringLiteral("Este dispositivo no permite desmontarse desde acá."));
        return false;
    }

    auto *act = new Active;
    act->state = State::Unmounting;
    act->device = dev;
    act->access = access;
    m_active.insert(id, act);
    Q_EMIT busyChanged(id, true);

    // Ya estaba desmontado: completar como éxito sin llamar teardown().
    if (!access->isAccessible() || access->filePath().isEmpty()) {
        QTimer::singleShot(0, this, [this, id]() {
            Active *a = m_active.value(id);
            if (!a || a->state != State::Unmounting)
                return;
            completeUnmount(id, true, QString());
        });
        return true;
    }

    act->timer = new QTimer(this);
    act->timer->setSingleShot(true);
    act->timer->setInterval(kOperationTimeoutMs);
    connect(act->timer, &QTimer::timeout, this, [this, id]() { handleTimeout(id); });

    act->connection = connect(access, &Solid::StorageAccess::teardownDone, this,
                              [this, id](Solid::ErrorType error, const QVariant &data, const QString &sigUdi) {
                                  if (!sigUdi.isEmpty() && sigUdi != id)
                                      return;
                                  QMetaObject::invokeMethod(
                                      this,
                                      [this, id, error, data]() { handleTeardownDone(id, error, data); },
                                      Qt::QueuedConnection);
                              });
    act->timer->start();

    if (!access->teardown()) {
        QTimer::singleShot(0, this, [this, id]() {
            Active *a = m_active.value(id);
            if (!a || a->state != State::Unmounting)
                return;
            completeUnmount(id, false, QStringLiteral("Este dispositivo no permite desmontarse desde acá."));
        });
    }
    return true;
}

MountManager::State MountManager::state(const QString &udi) const
{
    const Active *act = m_active.value(udi.trimmed());
    return act ? act->state : State::Idle;
}

bool MountManager::isBusy(const QString &udi) const
{
    return m_active.contains(udi.trimmed());
}

QString MountManager::mountPathFor(const QString &udi) const
{
    const QString id = udi.trimmed();
    if (id.isEmpty())
        return QString();
    Solid::Device dev(id);
    if (!dev.isValid())
        return QString();
    const Solid::StorageAccess *access = dev.as<Solid::StorageAccess>();
    if (!access || !access->isAccessible())
        return QString();
    return access->filePath();
}

bool MountManager::isMounted(const QString &udi) const
{
    return !mountPathFor(udi).isEmpty();
}

void MountManager::handleSetupDone(const QString &udi, Solid::ErrorType error, const QVariant &data)
{
    Active *act = m_active.value(udi);
    if (!act || act->state != State::Mounting)
        return;

    bool ok = (error == Solid::NoError);
    QString path;

    Solid::StorageAccess *access = act->access;
    if (access && access->isAccessible())
        path = access->filePath();

    // Si Solid devuelve AlreadyMounted (u otro error) pero la unidad ya está
    // accesible, para el usuario el resultado es exitoso.
    if (!ok && access && access->isAccessible() && !access->filePath().isEmpty()) {
        ok = true;
        path = access->filePath();
    }

    if (ok && path.isEmpty()) {
        Solid::Device fresh(udi);
        if (fresh.isValid()) {
            if (const Solid::StorageAccess *a = fresh.as<Solid::StorageAccess>()) {
                if (a->isAccessible())
                    path = a->filePath();
            }
        }
    }

    const QString message = ok ? QString() : translateError(error, data, Op::Mount);
    completeMount(udi, ok, path, message);
}

void MountManager::handleTeardownDone(const QString &udi, Solid::ErrorType error, const QVariant &data)
{
    Active *act = m_active.value(udi);
    if (!act || act->state != State::Unmounting)
        return;

    bool ok = (error == Solid::NoError);

    if (!ok) {
        // AlreadyUnmounted/NotMounted o el dispositivo desapareció: el objetivo
        // (que no quede montado) se cumplió.
        Solid::Device fresh(udi);
        if (!fresh.isValid()) {
            ok = true;
        } else if (const Solid::StorageAccess *a = fresh.as<Solid::StorageAccess>()) {
            if (!a->isAccessible())
                ok = true;
        } else if (act->access && !act->access->isAccessible()) {
            ok = true;
        }
    }

    const QString message = ok ? QString() : translateError(error, data, Op::Unmount);
    completeUnmount(udi, ok, message);
}

void MountManager::handleTimeout(const QString &udi)
{
    Active *act = m_active.value(udi);
    if (!act)
        return;

    if (act->state == State::Mounting) {
        Solid::Device fresh(udi);
        if (fresh.isValid()) {
            if (const Solid::StorageAccess *a = fresh.as<Solid::StorageAccess>()) {
                if (a->isAccessible() && !a->filePath().isEmpty()) {
                    completeMount(udi, true, a->filePath(), QString());
                    return;
                }
            }
        }
        if (act->access && act->access->isAccessible() && !act->access->filePath().isEmpty()) {
            completeMount(udi, true, act->access->filePath(), QString());
            return;
        }
        completeMount(udi, false, QString(),
                      QStringLiteral("La operación de montaje tardó demasiado y no respondió. Probá de nuevo."));
        return;
    }

    if (act->state == State::Unmounting) {
        bool stillMounted = false;
        Solid::Device fresh(udi);
        if (fresh.isValid()) {
            if (const Solid::StorageAccess *a = fresh.as<Solid::StorageAccess>())
                stillMounted = a->isAccessible();
        } else if (act->access) {
            stillMounted = act->access->isAccessible();
        }
        if (!stillMounted) {
            completeUnmount(udi, true, QString());
            return;
        }
        completeUnmount(udi, false,
                        QStringLiteral("La operación de desmontaje tardó demasiado y no respondió. Probá de nuevo."));
    }
}

void MountManager::completeMount(const QString &udi, bool ok, const QString &mountPath, const QString &errorString)
{
    Active *act = m_active.value(udi);
    if (!act || act->state != State::Mounting)
        return;
    m_active.remove(udi);

    // Se libera el Active (desconecta la señal y suelta el Solid::Device) antes
    // de avisar a los clientes, para que consulten state()/isBusy() en limpio.
    delete act;

    Q_EMIT busyChanged(udi, false);
    Q_EMIT mountFinished(udi, ok, ok ? mountPath : QString(), ok ? QString() : errorString);
}

void MountManager::completeUnmount(const QString &udi, bool ok, const QString &errorString)
{
    Active *act = m_active.value(udi);
    if (!act || act->state != State::Unmounting)
        return;
    m_active.remove(udi);
    delete act;

    Q_EMIT busyChanged(udi, false);
    Q_EMIT unmountFinished(udi, ok, ok ? QString() : errorString);
}

void MountManager::queueMountFailure(const QString &udi, const QString &errorString)
{
    QTimer::singleShot(0, this, [this, udi, errorString]() {
        Q_EMIT mountFinished(udi, false, QString(), errorString);
    });
}

void MountManager::queueUnmountFailure(const QString &udi, const QString &errorString)
{
    QTimer::singleShot(0, this, [this, udi, errorString]() {
        Q_EMIT unmountFinished(udi, false, errorString);
    });
}
