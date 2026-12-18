import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ApplicationWindow {
    id: root
    width: 1200
    height: 780
    minimumWidth: 920
    minimumHeight: 600
    visible: true
    title: mindweaveMetadata.projectName + " " + mindweaveMetadata.projectVersion + " — Managed Environment"
    color: "#0F1318"

    property int currentPage: 0
    readonly property var navItems: [
        "Dashboard",
        "Onboarding & Understanding",
        "Environment & Apps",
        "Workflows",
        "Treasury",
        "Comms & Documents",
        "Multi-Branch",
        "Sentinel & Backups",
        "Enterprise Admin"
    ]

    RowLayout {
        anchors.fill: parent
        spacing: 0

        Rectangle {
            Layout.fillHeight: true
            Layout.preferredWidth: 244
            color: "#151A22"
            border.color: "#222A35"
            border.width: 1

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 16
                spacing: 8

                Text {
                    text: mindweaveMetadata.projectName + " " + mindweaveMetadata.projectVersion
                    color: "#F3F5F7"
                    font.pixelSize: 18
                    font.weight: Font.DemiBold
                }

                Text {
                    text: mindweaveEcosystem.managedEnvironmentMode ? "Managed Environment Mode" : "Standard View"
                    color: "#67A9FF"
                    font.pixelSize: 11
                }

                Rectangle { Layout.fillWidth: true; height: 1; color: "#252E3A"; Layout.topMargin: 6; Layout.bottomMargin: 6 }

                Repeater {
                    model: root.navItems
                    Button {
                        Layout.fillWidth: true
                        text: modelData
                        highlighted: root.currentPage === index
                        onClicked: root.currentPage = index
                        background: Rectangle {
                            radius: 6
                            color: root.currentPage === index ? "#223247" : (parent.hovered ? "#1D242E" : "transparent")
                        }
                        contentItem: Text {
                            text: parent.text
                            color: root.currentPage === index ? "#E8F1FF" : "#AAB4C2"
                            font.pixelSize: 13
                            verticalAlignment: Text.AlignVCenter
                            leftPadding: 10
                        }
                    }
                }

                Item { Layout.fillHeight: true }

                Rectangle {
                    Layout.fillWidth: true
                    radius: 6
                    color: mindweaveEcosystem.lockdownActive ? "#4B1E24" : "#1A222B"
                    border.color: mindweaveEcosystem.lockdownActive ? "#D95360" : "#283340"
                    border.width: 1
                    implicitHeight: statusCol.implicitHeight + 16

                    ColumnLayout {
                        id: statusCol
                        anchors.fill: parent
                        anchors.margins: 8
                        spacing: 3
                        Text {
                            text: mindweaveEcosystem.lockdownActive ? "LOCKDOWN ACTIVE" : "Core Operational"
                            color: mindweaveEcosystem.lockdownActive ? "#FF9DA6" : "#7FD69E"
                            font.pixelSize: 11
                            font.weight: Font.DemiBold
                        }
                        Text { text: "Services: " + mindweaveEcosystem.runningServices + "/" + mindweaveEcosystem.registeredServices; color: "#9AA5B4"; font.pixelSize: 11 }
                        Text { text: "Audit Chain: " + (mindweaveEcosystem.auditChainValid ? "Valid" : "Check"); color: "#9AA5B4"; font.pixelSize: 11 }
                    }
                }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 54
                color: "#131820"
                border.color: "#222A35"
                border.width: 1
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 24
                    anchors.rightMargin: 24
                    Text { text: root.navItems[root.currentPage]; color: "#F3F5F7"; font.pixelSize: 16; font.weight: Font.DemiBold }
                    Item { Layout.fillWidth: true }
                    Text {
                        text: mindweaveEcosystem.activeOrgName.length > 0
                            ? mindweaveEcosystem.activeOrgName + " (" + mindweaveEcosystem.activeOrgId + ")"
                            : "No Organisation Active"
                        color: "#8D99A8"
                        font.pixelSize: 12
                    }
                    Button { text: "Refresh"; onClicked: mindweaveEcosystem.refreshDashboard() }
                }
            }

            StackLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                currentIndex: root.currentPage

                // 0: Dashboard
                ScrollView {
                    contentWidth: availableWidth
                    ColumnLayout {
                        width: parent.width - 48; x: 24; y: 20; spacing: 14
                        Text { text: mindweaveEcosystem.statusMessage; color: "#CBD5E1"; font.pixelSize: 13; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                        GridLayout {
                            columns: 3; columnSpacing: 12; rowSpacing: 12; Layout.fillWidth: true
                            Repeater {
                                model: [
                                    { label: "Running Services", val: mindweaveEcosystem.runningServices + " / " + mindweaveEcosystem.registeredServices },
                                    { label: "OpenSSL 3 / TLS", val: mindweaveEcosystem.openSslLinked ? "Linked (TLS 1.3)" : "Not Linked" },
                                    { label: "SQLite3 Driver", val: mindweaveEcosystem.sqliteLinked ? "Linked" : "Not Linked" },
                                    { label: "PostgreSQL (libpq)", val: mindweaveEcosystem.postgresLinked ? "Linked" : "Not Linked" },
                                    { label: "Audit Hash Chain", val: mindweaveEcosystem.auditChainValid ? "Verified" : "Check" },
                                    { label: "Documents / Syncs", val: mindweaveEcosystem.documentCount + " / " + mindweaveEcosystem.syncCount }
                                ]
                                Rectangle {
                                    Layout.fillWidth: true; implicitHeight: 70; radius: 8; color: "#161C25"; border.color: "#25303E"; border.width: 1
                                    ColumnLayout {
                                        anchors.fill: parent; anchors.margins: 12; spacing: 4
                                        Text { text: modelData.label; color: "#7F8E9F"; font.pixelSize: 11 }
                                        Text { text: modelData.val; color: "#F1F5F9"; font.pixelSize: 13; font.weight: Font.DemiBold; elide: Text.ElideRight; Layout.fillWidth: true }
                                    }
                                }
                            }
                        }
                        Text { text: "Active Cipher Suite: " + mindweaveEcosystem.cipherSuite; color: "#93C5FD"; font.pixelSize: 12; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                        Button { text: "Generate Executive Report JSON"; onClicked: mindweaveEcosystem.exportReportJson() }
                        TextArea {
                            Layout.fillWidth: true; Layout.preferredHeight: 220; readOnly: true
                            text: mindweaveEcosystem.lastReportJson; color: "#D1FAE5"; font.family: "monospace"; font.pixelSize: 12
                            background: Rectangle { color: "#0B0F14"; radius: 6; border.color: "#25303E"; border.width: 1 }
                        }
                    }
                }

                // 1: Onboarding & Understanding
                ScrollView {
                    contentWidth: availableWidth
                    ColumnLayout {
                        width: parent.width - 48; x: 24; y: 20; spacing: 12
                        Text { text: "Bootstrap Organisation"; color: "#E6EBF0"; font.pixelSize: 15; font.weight: Font.DemiBold }
                        GridLayout {
                            columns: 2; Layout.fillWidth: true; columnSpacing: 12; rowSpacing: 8
                            TextField { id: orgIdField; placeholderText: "Organisation ID"; Layout.fillWidth: true }
                            TextField { id: orgNameField; placeholderText: "Organisation Name"; Layout.fillWidth: true }
                            TextField { id: leaderIdField; placeholderText: "Leader Account ID"; Layout.fillWidth: true }
                            TextField { id: leaderNameField; placeholderText: "Leader Display Name"; Layout.fillWidth: true }
                            TextField { id: leaderEmailField; placeholderText: "Leader Email"; Layout.columnSpan: 2; Layout.fillWidth: true }
                        }
                        Button {
                            text: "Bootstrap Organisation"
                            onClicked: mindweaveEcosystem.onboardOrganisation(orgIdField.text, orgNameField.text, leaderIdField.text, leaderNameField.text, leaderEmailField.text)
                        }
                        Text { text: "Describe Organisation"; color: "#E6EBF0"; font.pixelSize: 15; font.weight: Font.DemiBold; Layout.topMargin: 10 }
                        TextArea { id: descField; Layout.fillWidth: true; Layout.preferredHeight: 110; placeholderText: "Describe activities, free vs billed services, branches, policies..." }
                        RowLayout {
                            spacing: 12
                            Button { text: "Analyze & Submit Proposal"; onClicked: mindweaveEcosystem.runUnderstanding(descField.text) }
                            Button { text: "Approve Model (Human Authority)"; onClicked: mindweaveEcosystem.approveModel() }
                        }
                        Text { text: "Detected Signals: " + mindweaveEcosystem.detectedSignals.join(", "); color: "#93C5FD"; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                        Text { text: "Ambiguities: " + mindweaveEcosystem.ambiguities.join(" | "); color: "#FCD34D"; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                    }
                }

                // 2: Environment & Apps
                ScrollView {
                    contentWidth: availableWidth
                    ColumnLayout {
                        width: parent.width - 48; x: 24; y: 20; spacing: 12
                        Text { text: "Enabled Modules (" + mindweaveEcosystem.enabledModules.length + ")"; color: "#7FD69E"; font.pixelSize: 14; font.weight: Font.DemiBold }
                        Repeater { model: mindweaveEcosystem.enabledModules; Text { text: "• " + modelData.title + " (" + modelData.key + ")"; color: "#D1D5DB"; font.pixelSize: 12 } }
                        Text { text: "Excluded Modules (" + mindweaveEcosystem.excludedModules.length + ")"; color: "#FCA5A5"; font.pixelSize: 14; font.weight: Font.DemiBold; Layout.topMargin: 8 }
                        Repeater { model: mindweaveEcosystem.excludedModules; Text { text: "• " + modelData.title + " — " + modelData.reason; color: "#9CA3AF"; font.pixelSize: 12 } }
                        RowLayout {
                            Layout.fillWidth: true; Layout.topMargin: 12
                            TextField { id: appIdField; placeholderText: "App ID"; Layout.fillWidth: true }
                            TextField { id: appNameField; placeholderText: "App Name"; Layout.fillWidth: true }
                            TextField { id: appCapField; placeholderText: "Capability Key"; Layout.fillWidth: true }
                            Button { text: "Propose App"; onClicked: mindweaveEcosystem.registerApp(appIdField.text, appNameField.text, appCapField.text) }
                            Button { text: "Approve App"; onClicked: mindweaveEcosystem.approveApp(appIdField.text) }
                        }
                        Repeater { model: mindweaveEcosystem.registeredApps; Text { text: "App: " + modelData.name + " [" + modelData.id + "] — " + (modelData.active ? "Active" : "Pending"); color: "#CBD5E1"; font.pixelSize: 12 } }
                    }
                }

                // 3: Workflows
                ScrollView {
                    contentWidth: availableWidth
                    ColumnLayout {
                        width: parent.width - 48; x: 24; y: 20; spacing: 10
                        Text { text: "Active Workflows (" + mindweaveEcosystem.workflows.length + ")"; color: "#E6EBF0"; font.pixelSize: 15; font.weight: Font.DemiBold }
                        Repeater { model: mindweaveEcosystem.workflows; Text { text: "• " + modelData.name + " (" + modelData.id + ") — " + modelData.steps + " steps"; color: "#CBD5E1"; font.pixelSize: 13 } }
                    }
                }

                // 4: Treasury
                ScrollView {
                    contentWidth: availableWidth
                    ColumnLayout {
                        width: parent.width - 48; x: 24; y: 20; spacing: 12
                        Text { text: "MINDWEAVE Treasury"; color: "#E6EBF0"; font.pixelSize: 15; font.weight: Font.DemiBold }
                        Text { text: mindweaveEcosystem.treasurySummary; color: "#93C5FD"; font.pixelSize: 13 }
                        RowLayout {
                            Layout.fillWidth: true
                            TextField { id: acctIdField; placeholderText: "Account ID (e.g. acct-cash)"; Layout.fillWidth: true }
                            TextField { id: acctNameField; placeholderText: "Account Name"; Layout.fillWidth: true }
                            TextField { id: acctBalField; placeholderText: "Opening Minor Units"; Layout.preferredWidth: 160 }
                            Button { text: "Create Account"; onClicked: mindweaveEcosystem.createTreasuryAccount(acctIdField.text, acctNameField.text, Number(acctBalField.text)) }
                        }
                        Text { text: "Internal double-entry accounting only. Real fund custody and settlement require a licensed financial institution."; color: "#9AA5B4"; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                    }
                }

                // 5: Comms & Documents
                ScrollView {
                    contentWidth: availableWidth
                    ColumnLayout {
                        width: parent.width - 48; x: 24; y: 20; spacing: 12
                        Text { text: "Communications"; color: "#E6EBF0"; font.pixelSize: 15; font.weight: Font.DemiBold }
                        RowLayout {
                            Layout.fillWidth: true
                            TextField { id: chanField; placeholderText: "Channel ID"; Layout.preferredWidth: 180 }
                            TextField { id: msgField; placeholderText: "Announcement message"; Layout.fillWidth: true }
                            Button { text: "Post Announcement"; onClicked: mindweaveEcosystem.postAnnouncement(chanField.text, msgField.text) }
                        }
                        Text { text: "Documents & Records (" + mindweaveEcosystem.documentCount + " active)"; color: "#E6EBF0"; font.pixelSize: 15; font.weight: Font.DemiBold; Layout.topMargin: 10 }
                        RowLayout {
                            Layout.fillWidth: true
                            TextField { id: docIdField; placeholderText: "Doc ID"; Layout.preferredWidth: 160 }
                            TextField { id: docTitleField; placeholderText: "Title"; Layout.fillWidth: true }
                        }
                        TextArea { id: docContentField; Layout.fillWidth: true; Layout.preferredHeight: 90; placeholderText: "Document content..." }
                        Button { text: "Save Versioned Document"; onClicked: mindweaveEcosystem.saveDocument(docIdField.text, docTitleField.text, docContentField.text) }
                    }
                }

                // 6: Multi-Branch
                ScrollView {
                    contentWidth: availableWidth
                    ColumnLayout {
                        width: parent.width - 48; x: 24; y: 20; spacing: 10
                        Text { text: "Multi-Branch Topology (" + mindweaveEcosystem.branches.length + ")"; color: "#E6EBF0"; font.pixelSize: 15; font.weight: Font.DemiBold }
                        Text { text: "OpenSSL mTLS Transport: " + (mindweaveEcosystem.tlsLibraryLinked ? "Enabled (TLS 1.2/1.3)" : "Unavailable"); color: "#7FD69E" }
                        Repeater { model: mindweaveEcosystem.branches; Text { text: "• " + modelData.name + " [" + modelData.id + "] — " + (modelData.online ? "Online" : "Offline"); color: "#CBD5E1"; font.pixelSize: 13 } }
                    }
                }

                // 7: Sentinel & Backups
                ScrollView {
                    contentWidth: availableWidth
                    ColumnLayout {
                        width: parent.width - 48; x: 24; y: 20; spacing: 12
                        Text { text: "Sentinel Containment & Encrypted Backups"; color: "#E6EBF0"; font.pixelSize: 15; font.weight: Font.DemiBold }
                        RowLayout {
                            spacing: 10
                            TextField { id: lockdownReason; placeholderText: "Lockdown reason"; Layout.preferredWidth: 280 }
                            Button { text: "Trigger Lockdown"; onClicked: mindweaveEcosystem.triggerLockdown(lockdownReason.text) }
                            Button { text: "Lift Lockdown"; onClicked: mindweaveEcosystem.liftLockdown(lockdownReason.text) }
                        }
                        RowLayout {
                            spacing: 10
                            TextField { id: bkIdField; placeholderText: "Backup ID (e.g. bk-daily-1)"; Layout.preferredWidth: 240 }
                            Button { text: "Create Encrypted Backup"; onClicked: mindweaveEcosystem.createEncryptedBackup(bkIdField.text) }
                        }
                        Repeater { model: mindweaveEcosystem.backups; Text { text: "Backup " + modelData.id + " (" + modelData.format + ", " + modelData.bytes + " bytes)"; color: "#93C5FD"; font.pixelSize: 12 } }
                        Repeater { model: mindweaveEcosystem.alerts; Text { text: "Alert #" + modelData.id + ": " + modelData.summary; color: "#FCA5A5"; font.pixelSize: 12; wrapMode: Text.WordWrap; Layout.fillWidth: true } }
                    }
                }

                // 8: Enterprise Admin
                ScrollView {
                    contentWidth: availableWidth
                    ColumnLayout {
                        width: parent.width - 48; x: 24; y: 20; spacing: 12
                        Text { text: "Enterprise Administration & Monitoring"; color: "#E6EBF0"; font.pixelSize: 15; font.weight: Font.DemiBold }
                        Text { text: "Backends: " + mindweaveEcosystem.databaseStatus; color: "#CBD5E1"; font.pixelSize: 12; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                        CheckBox { text: "Managed Environment Mode"; checked: mindweaveEcosystem.managedEnvironmentMode; onToggled: mindweaveEcosystem.managedEnvironmentMode = checked }
                        TextArea {
                            Layout.fillWidth: true; Layout.preferredHeight: 280; readOnly: true
                            text: mindweaveEcosystem.enterpriseMetricsJson; color: "#D1FAE5"; font.family: "monospace"; font.pixelSize: 12
                            background: Rectangle { color: "#0B0F14"; radius: 6; border.color: "#25303E"; border.width: 1 }
                        }
                    }
                }
            }
        }
    }
}
