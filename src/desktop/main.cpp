#include "mindweave/ecosystem/ecosystem_host.hpp"
#include "mindweave/foundation/project_metadata.hpp"
#include "mindweave/network/secure_transport.hpp"
#include "mindweave/persistence/database.hpp"
#include "mindweave/sentinel/security_primitives.hpp"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QObject>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QStandardPaths>
#include <QString>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

#include <filesystem>
#include <string>

namespace {

QString toQString(std::string_view sv) {
    return QString::fromUtf8(sv.data(), static_cast<qsizetype>(sv.size()));
}

class MetadataBridge final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString projectName READ projectName CONSTANT)
    Q_PROPERTY(QString projectVersion READ projectVersion CONSTANT)
    Q_PROPERTY(QString projectDescription READ projectDescription CONSTANT)
    Q_PROPERTY(QString platformName READ platformName CONSTANT)
    Q_PROPERTY(QString cppStandard READ cppStandard CONSTANT)
    Q_PROPERTY(QString buildType READ buildType CONSTANT)

public:
    explicit MetadataBridge(QObject* parent = nullptr)
        : QObject(parent)
        , metadata_(mindweave::foundation::project_metadata()) {}

    [[nodiscard]] QString projectName() const { return toQString(metadata_.name); }
    [[nodiscard]] QString projectVersion() const { return QString::fromStdString(metadata_.version.to_string()); }
    [[nodiscard]] QString projectDescription() const { return toQString(metadata_.description); }
    [[nodiscard]] QString platformName() const { return toQString(mindweave::foundation::to_string(metadata_.platform)); }
    [[nodiscard]] QString cppStandard() const { return toQString(metadata_.cpp_standard); }
    [[nodiscard]] QString buildType() const { return toQString(metadata_.build_type); }

private:
    mindweave::foundation::ProjectMetadata metadata_;
};

class EcosystemBridge final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool initialized READ initialized NOTIFY stateChanged)
    Q_PROPERTY(bool managedEnvironmentMode READ managedEnvironmentMode WRITE setManagedEnvironmentMode NOTIFY stateChanged)
    Q_PROPERTY(QString activeOrgId READ activeOrgId NOTIFY stateChanged)
    Q_PROPERTY(QString activeOrgName READ activeOrgName NOTIFY stateChanged)
    Q_PROPERTY(QString activeActorId READ activeActorId NOTIFY stateChanged)
    Q_PROPERTY(QString statusMessage READ statusMessage NOTIFY stateChanged)
    Q_PROPERTY(QString lastReportJson READ lastReportJson NOTIFY stateChanged)
    Q_PROPERTY(QString enterpriseMetricsJson READ enterpriseMetricsJson NOTIFY stateChanged)
    Q_PROPERTY(QString treasurySummary READ treasurySummary NOTIFY stateChanged)
    Q_PROPERTY(bool lockdownActive READ lockdownActive NOTIFY stateChanged)
    Q_PROPERTY(bool auditChainValid READ auditChainValid NOTIFY stateChanged)
    Q_PROPERTY(bool serviceGraphValid READ serviceGraphValid NOTIFY stateChanged)
    Q_PROPERTY(int runningServices READ runningServices NOTIFY stateChanged)
    Q_PROPERTY(int registeredServices READ registeredServices NOTIFY stateChanged)
    Q_PROPERTY(QString cipherSuite READ cipherSuite NOTIFY stateChanged)
    Q_PROPERTY(QString databaseStatus READ databaseStatus NOTIFY stateChanged)
    Q_PROPERTY(bool tlsLibraryLinked READ tlsLibraryLinked CONSTANT)
    Q_PROPERTY(bool openSslLinked READ openSslLinked CONSTANT)
    Q_PROPERTY(bool sqliteLinked READ sqliteLinked CONSTANT)
    Q_PROPERTY(bool postgresLinked READ postgresLinked CONSTANT)
    Q_PROPERTY(QVariantList enabledModules READ enabledModules NOTIFY stateChanged)
    Q_PROPERTY(QVariantList excludedModules READ excludedModules NOTIFY stateChanged)
    Q_PROPERTY(QVariantList registeredApps READ registeredApps NOTIFY stateChanged)
    Q_PROPERTY(QVariantList workflows READ workflows NOTIFY stateChanged)
    Q_PROPERTY(QVariantList branches READ branches NOTIFY stateChanged)
    Q_PROPERTY(QVariantList backups READ backups NOTIFY stateChanged)
    Q_PROPERTY(QVariantList alerts READ alerts NOTIFY stateChanged)
    Q_PROPERTY(QVariantList detectedSignals READ detectedSignals NOTIFY stateChanged)
    Q_PROPERTY(QVariantList ambiguities READ ambiguities NOTIFY stateChanged)
    Q_PROPERTY(int syncCount READ syncCount NOTIFY stateChanged)
    Q_PROPERTY(int documentCount READ documentCount NOTIFY stateChanged)

public:
    explicit EcosystemBridge(std::filesystem::path dataDir, QObject* parent = nullptr)
        : QObject(parent)
        , host_(std::move(dataDir)) {
        QStringList dbs;
        for (const auto b : {
                 mindweave::persistence::DatabaseBackend::FileDurable,
                 mindweave::persistence::DatabaseBackend::Sqlite,
                 mindweave::persistence::DatabaseBackend::PostgreSql}) {
            const auto st = mindweave::persistence::describe_database_backend_status(b);
            dbs.append(QString::fromStdString(
                std::string{mindweave::persistence::to_string(b)} + ": " +
                (st.has_value() ? st.value() : st.error().message)
            ));
        }
        databaseStatus_ = dbs.join(QStringLiteral(" | "));
    }

    ~EcosystemBridge() override {
        host_.shutdown();
    }

    [[nodiscard]] bool initialized() const { return initialized_; }
    [[nodiscard]] bool managedEnvironmentMode() const { return managedEnvironmentMode_; }
    void setManagedEnvironmentMode(bool enabled) {
        if (managedEnvironmentMode_ != enabled) {
            managedEnvironmentMode_ = enabled;
            emit stateChanged();
        }
    }
    [[nodiscard]] QString activeOrgId() const { return activeOrgId_; }
    [[nodiscard]] QString activeOrgName() const { return activeOrgName_; }
    [[nodiscard]] QString activeActorId() const { return activeActorId_; }
    [[nodiscard]] QString statusMessage() const { return statusMessage_; }
    [[nodiscard]] QString lastReportJson() const { return lastReportJson_; }
    [[nodiscard]] QString enterpriseMetricsJson() const { return enterpriseMetricsJson_; }
    [[nodiscard]] QString treasurySummary() const { return treasurySummary_; }
    [[nodiscard]] bool lockdownActive() const { return lockdownActive_; }
    [[nodiscard]] bool auditChainValid() const { return auditChainValid_; }
    [[nodiscard]] bool serviceGraphValid() const { return serviceGraphValid_; }
    [[nodiscard]] int runningServices() const { return runningServices_; }
    [[nodiscard]] int registeredServices() const { return registeredServices_; }
    [[nodiscard]] QString cipherSuite() const { return cipherSuite_; }
    [[nodiscard]] QString databaseStatus() const { return databaseStatus_; }
    [[nodiscard]] bool tlsLibraryLinked() const { return mindweave::network::has_tls_library(); }
    [[nodiscard]] bool openSslLinked() const { return mindweave::sentinel::has_openssl_production_backend(); }
    [[nodiscard]] bool sqliteLinked() const { return mindweave::persistence::has_sqlite_driver(); }
    [[nodiscard]] bool postgresLinked() const { return mindweave::persistence::has_postgres_driver(); }
    [[nodiscard]] QVariantList enabledModules() const { return enabledModules_; }
    [[nodiscard]] QVariantList excludedModules() const { return excludedModules_; }
    [[nodiscard]] QVariantList registeredApps() const { return registeredApps_; }
    [[nodiscard]] QVariantList workflows() const { return workflows_; }
    [[nodiscard]] QVariantList branches() const { return branches_; }
    [[nodiscard]] QVariantList backups() const { return backups_; }
    [[nodiscard]] QVariantList alerts() const { return alerts_; }
    [[nodiscard]] QVariantList detectedSignals() const { return detectedSignals_; }
    [[nodiscard]] QVariantList ambiguities() const { return ambiguities_; }
    [[nodiscard]] int syncCount() const { return syncCount_; }
    [[nodiscard]] int documentCount() const { return documentCount_; }

    Q_INVOKABLE bool initialize() {
        const auto res = host_.initialize();
        if (!res) {
            statusMessage_ = QString::fromStdString("Initialization failed: " + res.error().message);
            emit stateChanged();
            return false;
        }
        initialized_ = true;
        statusMessage_ = QStringLiteral("EcosystemHost 0.2.0 initialized cleanly.");
        refreshDashboard();
        return true;
    }

    Q_INVOKABLE bool onboardOrganisation(
        const QString& orgId,
        const QString& orgName,
        const QString& leaderId,
        const QString& leaderName,
        const QString& leaderEmail
    ) {
        if (!initialized_ && !initialize()) return false;
        mindweave::core::BootstrapOrganisationRequest req;
        req.organisation_id = mindweave::core::OrganisationId{orgId.trimmed().toStdString()};
        req.organisation_name = orgName.trimmed().toStdString();
        req.leader_account_id = mindweave::core::AccountId{leaderId.trimmed().toStdString()};
        req.leader_display_name = leaderName.trimmed().toStdString();
        req.leader_email = leaderEmail.trimmed().toStdString();
        req.leader_device_id = mindweave::core::DeviceId{orgId.trimmed().toStdString() + "-desktop-1"};
        req.leader_device_name = "MINDWEAVE Desktop Workstation";
        req.leader_platform = mindweave::foundation::detect_platform();

        if (auto res = host_.core().bootstrap_organisation(req); !res) {
            statusMessage_ = QString::fromStdString("Onboarding failed: " + res.error().message);
            emit stateChanged();
            return false;
        }

        mindweave::org_model::OrganisationProfile profile;
        profile.organisation_id = req.organisation_id;
        profile.display_name = req.organisation_name;
        profile.purpose = "Onboarded via MINDWEAVE Desktop Managed Environment";
        if (auto mres = host_.org_models().create_model(
                req.organisation_id,
                req.leader_account_id,
                mindweave::org_model::ModelId{"mdl-" + req.organisation_id.value},
                profile
            );
            !mres) {
            statusMessage_ = QString::fromStdString("Model creation failed: " + mres.error().message);
            emit stateChanged();
            return false;
        }

        activeOrgId_ = orgId.trimmed();
        activeOrgName_ = orgName.trimmed();
        activeActorId_ = leaderId.trimmed();
        statusMessage_ = QStringLiteral("Organisation bootstrapped and model draft created.");
        refreshDashboard();
        return true;
    }

    Q_INVOKABLE bool runUnderstanding(const QString& descriptionText) {
        if (activeOrgId_.isEmpty() || activeActorId_.isEmpty()) return false;
        mindweave::understanding::OrganisationDescriptionInput input;
        input.organisation_id = mindweave::core::OrganisationId{activeOrgId_.toStdString()};
        input.proposing_actor_id = mindweave::core::AccountId{activeActorId_.toStdString()};
        input.organisation_name = activeOrgName_.toStdString();
        input.description_text = descriptionText.toStdString();

        const auto res = host_.understanding().analyze_and_submit(input, host_.org_models());
        if (!res) {
            statusMessage_ = QString::fromStdString("Understanding failed: " + res.error().message);
            emit stateChanged();
            return false;
        }

        detectedSignals_.clear();
        for (const auto& sig : res.value().detected_signals) {
            detectedSignals_.append(QString::fromStdString(sig));
        }
        ambiguities_.clear();
        for (const auto& amb : res.value().ambiguities) {
            ambiguities_.append(QString::fromStdString(amb));
        }
        statusMessage_ = QStringLiteral("Understanding proposal submitted for human approval.");
        refreshDashboard();
        return true;
    }

    Q_INVOKABLE bool approveModel() {
        if (activeOrgId_.isEmpty() || activeActorId_.isEmpty()) return false;
        const mindweave::core::OrganisationId orgId{activeOrgId_.toStdString()};
        const mindweave::core::AccountId actorId{activeActorId_.toStdString()};
        if (auto res = host_.org_models().approve_model(orgId, actorId); !res) {
            statusMessage_ = QString::fromStdString("Approval failed: " + res.error().message);
            emit stateChanged();
            return false;
        }
        (void)host_.core().flush_service_events();
        statusMessage_ = QStringLiteral("Model approved; downstream subsystems synchronized reactively.");
        refreshDashboard();
        return true;
    }

    Q_INVOKABLE bool registerApp(const QString& appId, const QString& appName, const QString& capabilityKey) {
        if (activeOrgId_.isEmpty() || activeActorId_.isEmpty()) return false;
        mindweave::runtime::DeclarativeAppManifest manifest;
        manifest.app_id = appId.trimmed().toStdString();
        manifest.organisation_id = mindweave::core::OrganisationId{activeOrgId_.toStdString()};
        manifest.name = appName.trimmed().toStdString();
        manifest.description = "Registered from Managed Environment desktop shell";
        manifest.capability_key = capabilityKey.trimmed().toStdString();
        manifest.origin = mindweave::org_model::InformationOrigin::OrganisationDeclared;
        manifest.screens.push_back(mindweave::runtime::AppScreenDefinition{
            "main",
            appName.trimmed().toStdString(),
            "form",
            {mindweave::runtime::AppFieldDefinition{"title", "Title", mindweave::runtime::FieldType::Text, true, {}}},
            mindweave::core::Permission::WorkspaceAccess
        });
        const auto reg = host_.apps().register_app_proposal(
            manifest.organisation_id,
            mindweave::core::AccountId{activeActorId_.toStdString()},
            std::move(manifest)
        );
        if (!reg) {
            statusMessage_ = QString::fromStdString("App rejected: " + reg.error().message);
            emit stateChanged();
            return false;
        }
        statusMessage_ = QStringLiteral("Declarative app validated and awaiting approval.");
        refreshDashboard();
        return true;
    }

    Q_INVOKABLE bool approveApp(const QString& appId) {
        if (activeOrgId_.isEmpty() || activeActorId_.isEmpty()) return false;
        const auto res = host_.apps().approve_app(
            mindweave::core::OrganisationId{activeOrgId_.toStdString()},
            mindweave::core::AccountId{activeActorId_.toStdString()},
            appId.trimmed().toStdString()
        );
        statusMessage_ = res
            ? QStringLiteral("Declarative app approved and activated.")
            : QString::fromStdString("App approval failed: " + res.error().message);
        refreshDashboard();
        return res.has_value();
    }

    Q_INVOKABLE bool saveDocument(const QString& docId, const QString& title, const QString& content) {
        if (activeOrgId_.isEmpty() || activeActorId_.isEmpty()) return false;
        const auto res = host_.documents().put_document(
            mindweave::core::OrganisationId{activeOrgId_.toStdString()},
            mindweave::core::AccountId{activeActorId_.toStdString()},
            docId.trimmed().toStdString(),
            title.trimmed().toStdString(),
            content.toStdString(),
            {"desktop"},
            "standard",
            false
        );
        statusMessage_ = res
            ? QStringLiteral("Document saved with SHA-256 integrity checksum.")
            : QString::fromStdString("Document save failed: " + res.error().message);
        refreshDashboard();
        return res.has_value();
    }

    Q_INVOKABLE bool postAnnouncement(const QString& channelId, const QString& message) {
        if (activeOrgId_.isEmpty() || activeActorId_.isEmpty()) return false;
        const mindweave::core::OrganisationId orgId{activeOrgId_.toStdString()};
        const mindweave::core::AccountId actorId{activeActorId_.toStdString()};
        (void)host_.comms().create_channel(orgId, actorId, channelId.trimmed().toStdString());
        const auto res = host_.comms().post_message(
            orgId, actorId, channelId.trimmed().toStdString(), message.toStdString(), true
        );
        statusMessage_ = res
            ? QStringLiteral("Announcement published to channel.")
            : QString::fromStdString("Message failed: " + res.error().message);
        refreshDashboard();
        return res.has_value();
    }

    Q_INVOKABLE bool createTreasuryAccount(const QString& accountId, const QString& name, qint64 openingBalanceMinor) {
        if (activeOrgId_.isEmpty() || activeActorId_.isEmpty()) return false;
        const mindweave::core::OrganisationId orgId{activeOrgId_.toStdString()};
        const mindweave::core::AccountId actorId{activeActorId_.toStdString()};
        mindweave::treasury::LedgerAccount acct;
        acct.account_id = accountId.trimmed().toStdString();
        acct.organisation_id = orgId;
        acct.name = name.trimmed().toStdString();
        acct.type = mindweave::treasury::AccountType::Asset;
        acct.currency_code = "USD";
        acct.balance_minor = static_cast<std::int64_t>(openingBalanceMinor);
        const auto res = host_.treasury().create_account(orgId, actorId, std::move(acct));
        statusMessage_ = res
            ? QStringLiteral("Treasury ledger account created.")
            : QString::fromStdString("Treasury account failed: " + res.error().message);
        refreshDashboard();
        return res.has_value();
    }

    Q_INVOKABLE bool createEncryptedBackup(const QString& backupId) {
        if (activeOrgId_.isEmpty() || activeActorId_.isEmpty()) return false;
        const mindweave::core::OrganisationId orgId{activeOrgId_.toStdString()};
        const mindweave::core::AccountId actorId{activeActorId_.toStdString()};
        const auto payload = host_.org_models().get_model(orgId, actorId);
        const std::string body = payload
            ? mindweave::persistence::serialize_organisational_model(payload.value())
            : std::string{"mindweave-snapshot:" + orgId.value};
        const auto res = host_.enterprise().create_encrypted_backup(
            orgId, actorId, backupId.trimmed().toStdString(), body
        );
        statusMessage_ = res
            ? QString::fromStdString("Encrypted backup created (" + res.value().cipher_format + ").")
            : QString::fromStdString("Backup failed: " + res.error().message);
        refreshDashboard();
        return res.has_value();
    }

    Q_INVOKABLE bool triggerLockdown(const QString& reason) {
        if (activeOrgId_.isEmpty() || activeActorId_.isEmpty()) return false;
        const auto res = host_.sentinel().trigger_emergency_lockdown(
            mindweave::core::OrganisationId{activeOrgId_.toStdString()},
            mindweave::core::AccountId{activeActorId_.toStdString()},
            reason.trimmed().isEmpty() ? std::string{"Operator-initiated desktop lockdown"} : reason.toStdString()
        );
        statusMessage_ = res ? QStringLiteral("Emergency lockdown active.") : QString::fromStdString(res.error().message);
        refreshDashboard();
        return res.has_value();
    }

    Q_INVOKABLE bool liftLockdown(const QString& reason) {
        if (activeOrgId_.isEmpty() || activeActorId_.isEmpty()) return false;
        const auto res = host_.sentinel().lift_emergency_lockdown(
            mindweave::core::OrganisationId{activeOrgId_.toStdString()},
            mindweave::core::AccountId{activeActorId_.toStdString()},
            reason.trimmed().isEmpty() ? std::string{"Operator cleared lockdown"} : reason.toStdString()
        );
        statusMessage_ = res ? QStringLiteral("Emergency lockdown lifted.") : QString::fromStdString(res.error().message);
        refreshDashboard();
        return res.has_value();
    }

    Q_INVOKABLE QString exportReportJson() {
        if (activeOrgId_.isEmpty() || activeActorId_.isEmpty()) return QStringLiteral("{}");
        const auto rep = host_.executive_report(
            mindweave::core::OrganisationId{activeOrgId_.toStdString()},
            mindweave::core::AccountId{activeActorId_.toStdString()}
        );
        if (!rep) {
            statusMessage_ = QString::fromStdString("Report failed: " + rep.error().message);
            emit stateChanged();
            return QStringLiteral("{}");
        }
        lastReportJson_ = QString::fromStdString(mindweave::operations::format_executive_report_json(rep.value()));
        emit stateChanged();
        return lastReportJson_;
    }

    Q_INVOKABLE void refreshDashboard() {
        const auto health = host_.health_report();
        serviceGraphValid_ = health.service_graph_valid;
        auditChainValid_ = health.audit_chain_valid;
        runningServices_ = static_cast<int>(health.running_services);
        registeredServices_ = static_cast<int>(health.registered_services);
        cipherSuite_ = QString::fromStdString(health.cipher_suite);
        syncCount_ = static_cast<int>(health.model_approved_sync_count);

        enabledModules_.clear();
        excludedModules_.clear();
        registeredApps_.clear();
        workflows_.clear();
        branches_.clear();
        backups_.clear();
        alerts_.clear();
        lockdownActive_ = false;
        documentCount_ = 0;
        treasurySummary_ = QStringLiteral("No active organisation.");

        const mindweave::core::OrganisationId orgId{
            activeOrgId_.isEmpty() ? std::string{"system"} : activeOrgId_.toStdString()
        };
        const auto metrics = host_.enterprise().collect_metrics(
            orgId,
            health.initialized,
            health.registered_services,
            health.running_services,
            health.service_graph_valid,
            health.essential_core_operational
        );
        enterpriseMetricsJson_ = QString::fromStdString(host_.enterprise().format_metrics_json(metrics));

        if (!activeOrgId_.isEmpty()) {
            lockdownActive_ = host_.sentinel().is_locked_down(orgId);
            documentCount_ = static_cast<int>(host_.documents().active_document_count(orgId));

            const auto tsum = host_.treasury().summary(orgId);
            const auto stmt = host_.treasury().generate_financial_statement(orgId);
            treasurySummary_ = QString::fromStdString(
                "Accounts: " + std::to_string(tsum.account_count) +
                " | Ledger entries: " + std::to_string(tsum.ledger_entries) +
                " | Assets (minor): " + std::to_string(stmt.total_assets_minor) +
                " | Balanced: " + (stmt.balanced ? "yes" : "no")
            );

            if (const auto env = host_.environments().latest_environment(orgId); env.has_value()) {
                for (const auto& mod : env.value().enabled_modules) {
                    QVariantMap m;
                    m.insert(QStringLiteral("key"), QString::fromStdString(mod.module_key));
                    m.insert(QStringLiteral("title"), QString::fromStdString(mod.display_name));
                    m.insert(QStringLiteral("reason"), QString::fromStdString(mod.status_reason));
                    enabledModules_.append(m);
                }
                for (const auto& excl : env.value().excluded_modules) {
                    QVariantMap m;
                    m.insert(QStringLiteral("key"), QString::fromStdString(excl));
                    m.insert(QStringLiteral("title"), QString::fromStdString(excl));
                    m.insert(QStringLiteral("reason"), QStringLiteral("Explicitly excluded by model"));
                    excludedModules_.append(m);
                }
            }

            for (const auto& app : host_.apps().list_apps(orgId)) {
                QVariantMap item;
                item.insert(QStringLiteral("id"), QString::fromStdString(app.app_id));
                item.insert(QStringLiteral("name"), QString::fromStdString(app.name));
                item.insert(QStringLiteral("active"), app.status == mindweave::runtime::AppLifecycleStatus::Active);
                registeredApps_.append(item);
            }

            for (const auto& wf : host_.workflows().list_workflows(orgId)) {
                QVariantMap item;
                item.insert(QStringLiteral("id"), QString::fromStdString(wf.workflow_id));
                item.insert(QStringLiteral("name"), QString::fromStdString(wf.name));
                item.insert(QStringLiteral("steps"), static_cast<int>(wf.steps.size()));
                workflows_.append(item);
            }

            for (const auto& br : host_.coordination().branches(orgId)) {
                QVariantMap item;
                item.insert(QStringLiteral("id"), QString::fromStdString(br.unit_id.value));
                item.insert(QStringLiteral("name"), QString::fromStdString(br.name));
                item.insert(QStringLiteral("online"), br.online);
                branches_.append(item);
            }

            for (const auto& bk : host_.enterprise().list_backups(orgId)) {
                QVariantMap item;
                item.insert(QStringLiteral("id"), QString::fromStdString(bk.backup_id));
                item.insert(QStringLiteral("format"), QString::fromStdString(bk.cipher_format));
                item.insert(QStringLiteral("bytes"), static_cast<int>(bk.byte_size));
                backups_.append(item);
            }

            for (const auto& alert : host_.sentinel().alerts_for_organisation(orgId)) {
                QVariantMap item;
                item.insert(QStringLiteral("id"), static_cast<int>(alert.id));
                item.insert(QStringLiteral("summary"), QString::fromStdString(alert.summary));
                alerts_.append(item);
            }
        }

        emit stateChanged();
    }

signals:
    void stateChanged();

private:
    mindweave::ecosystem::EcosystemHost host_;
    bool initialized_{false};
    bool managedEnvironmentMode_{true};
    bool lockdownActive_{false};
    bool auditChainValid_{false};
    bool serviceGraphValid_{false};
    int runningServices_{0};
    int registeredServices_{0};
    int syncCount_{0};
    int documentCount_{0};
    QString activeOrgId_;
    QString activeOrgName_;
    QString activeActorId_;
    QString statusMessage_{QStringLiteral("Ready to initialize MINDWEAVE EcosystemHost 0.2.0.")};
    QString lastReportJson_{QStringLiteral("{}")};
    QString enterpriseMetricsJson_{QStringLiteral("{}")};
    QString treasurySummary_;
    QString cipherSuite_;
    QString databaseStatus_;
    QVariantList enabledModules_;
    QVariantList excludedModules_;
    QVariantList registeredApps_;
    QVariantList workflows_;
    QVariantList branches_;
    QVariantList backups_;
    QVariantList alerts_;
    QVariantList detectedSignals_;
    QVariantList ambiguities_;
};

} // namespace

int main(int argc, char* argv[]) {
    QGuiApplication app(argc, argv);

    bool smokeTest = false;
    for (int i = 1; i < argc; ++i) {
        if (QString::fromLocal8Bit(argv[i]) == QStringLiteral("--smoke-test")) {
            smokeTest = true;
        }
    }

    const auto meta = mindweave::foundation::project_metadata();
    QGuiApplication::setApplicationName(toQString(meta.name));
    QGuiApplication::setApplicationVersion(QString::fromStdString(meta.version.to_string()));

    const QString appDataRoot = smokeTest
        ? QStringLiteral("/tmp/mindweave_qt_smoke")
        : QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    const std::filesystem::path dataDir = appDataRoot.isEmpty()
        ? std::filesystem::path{"mindweave-data"}
        : std::filesystem::path{appDataRoot.toStdString()};

    MetadataBridge metadataBridge;
    EcosystemBridge ecosystemBridge(dataDir);
    ecosystemBridge.initialize();

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("mindweaveMetadata"), &metadataBridge);
    engine.rootContext()->setContextProperty(QStringLiteral("mindweaveEcosystem"), &ecosystemBridge);

    const QUrl mainQmlUrl(QStringLiteral("qrc:/Mindweave/Desktop/qml/Main.qml"));
    QObject::connect(
        &engine,
        &QQmlApplicationEngine::objectCreated,
        &app,
        [mainQmlUrl, smokeTest](QObject* obj, const QUrl& objUrl) {
            if (obj == nullptr && mainQmlUrl == objUrl) {
                QCoreApplication::exit(-1);
                return;
            }
            if (smokeTest && obj != nullptr) {
                QTimer::singleShot(150, []() { QCoreApplication::quit(); });
            }
        },
        Qt::QueuedConnection
    );

    engine.load(mainQmlUrl);
    return app.exec();
}

#include "main.moc"
