#pragma once

// Structured finding collector & JSON serializer for the Adamz Recovery
// Security & Reliability Audit Framework.

#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace adamz_audit {

struct AuditFinding {
    std::string finding_id;
    std::string severity;             // critical | high | medium | low | info
    std::string affected_file;
    std::string location;
    std::string vulnerability_description;
    std::string reproduction_scenario;
    std::string recommended_remediation;
    std::string regression_test_reference;
    std::string verification_status;  // verified_pass | confirmed_finding | needs_review | suppressed_documented | unverified
};

inline std::string JsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    return out;
}

class FindingCollector {
public:
    explicit FindingCollector(std::string auditor_name) : auditor_name_(std::move(auditor_name)) {}

    void RecordPass(const std::string& id, const std::string& severity,
                    const std::string& file, const std::string& location,
                    const std::string& description, const std::string& scenario,
                    const std::string& remediation, const std::string& test_ref) {
        findings_.push_back(AuditFinding{
            id, severity, file, location, description, scenario, remediation, test_ref, "verified_pass"});
    }

    void RecordFinding(const std::string& id, const std::string& severity,
                       const std::string& file, const std::string& location,
                       const std::string& description, const std::string& scenario,
                       const std::string& remediation, const std::string& test_ref) {
        findings_.push_back(AuditFinding{
            id, severity, file, location, description, scenario, remediation, test_ref, "confirmed_finding"});
        ++confirmed_findings_;
        if (severity == "critical") ++confirmed_critical_;
        std::cerr << "[FINDING][" << severity << "] " << id << ": " << description << "\n";
    }

    void RecordUnverified(const std::string& id, const std::string& severity,
                          const std::string& file, const std::string& location,
                          const std::string& description, const std::string& scenario,
                          const std::string& remediation, const std::string& test_ref) {
        findings_.push_back(AuditFinding{
            id, severity, file, location, description, scenario, remediation, test_ref, "unverified"});
        ++unverified_count_;
    }

    void Check(bool ok, const std::string& id, const std::string& severity,
               const std::string& file, const std::string& location,
               const std::string& description, const std::string& scenario,
               const std::string& remediation, const std::string& test_ref) {
        if (ok) {
            RecordPass(id, severity, file, location, description, scenario, remediation, test_ref);
        } else {
            RecordFinding(id, severity, file, location, description, scenario, remediation, test_ref);
        }
    }

    // Proves a negative fixture check actually detected a planted vulnerability.
    void RecordFixtureDetection(bool detected, const std::string& id,
                                const std::string& file, const std::string& description,
                                const std::string& scenario, const std::string& test_ref) {
        Check(detected, id, "critical", file, "isolated_vulnerable_fixture",
              detected ? ("Detector verified: " + description)
                       : ("DETECTOR BLIND SPOT: failed to catch " + description),
              scenario,
              detected ? "No action needed; fixture proves auditor detects this vulnerability class."
                       : "Fix the auditor check so it fails closed when this vulnerability is present.",
              test_ref);
    }

    int confirmed_findings() const { return confirmed_findings_; }
    int confirmed_critical() const { return confirmed_critical_; }
    int unverified_count() const { return unverified_count_; }
    std::size_t total() const { return findings_.size(); }

    bool WriteJson(const std::string& path) const {
        std::ofstream out(path, std::ios::out | std::ios::trunc);
        if (!out) return false;
        out << "{\n";
        out << "  \"auditor\": \"" << JsonEscape(auditor_name_) << "\",\n";
        out << "  \"status\": \""
            << (confirmed_critical_ > 0 ? "fail_critical"
                : (confirmed_findings_ > 0 ? "findings_present"
                   : (unverified_count_ > 0 ? "partial_unverified" : "pass")))
            << "\",\n";
        out << "  \"total_checks\": " << findings_.size() << ",\n";
        out << "  \"confirmed_findings\": " << confirmed_findings_ << ",\n";
        out << "  \"confirmed_critical\": " << confirmed_critical_ << ",\n";
        out << "  \"unverified\": " << unverified_count_ << ",\n";
        out << "  \"findings\": [\n";
        for (std::size_t i = 0; i < findings_.size(); ++i) {
            const auto& f = findings_[i];
            out << "    {\n";
            out << "      \"finding_id\": \"" << JsonEscape(f.finding_id) << "\",\n";
            out << "      \"severity\": \"" << JsonEscape(f.severity) << "\",\n";
            out << "      \"affected_file\": \"" << JsonEscape(f.affected_file) << "\",\n";
            out << "      \"location\": \"" << JsonEscape(f.location) << "\",\n";
            out << "      \"vulnerability_description\": \"" << JsonEscape(f.vulnerability_description) << "\",\n";
            out << "      \"reproduction_scenario\": \"" << JsonEscape(f.reproduction_scenario) << "\",\n";
            out << "      \"recommended_remediation\": \"" << JsonEscape(f.recommended_remediation) << "\",\n";
            out << "      \"regression_test_reference\": \"" << JsonEscape(f.regression_test_reference) << "\",\n";
            out << "      \"verification_status\": \"" << JsonEscape(f.verification_status) << "\"\n";
            out << "    }" << (i + 1 < findings_.size() ? "," : "") << "\n";
        }
        out << "  ]\n";
        out << "}\n";
        return static_cast<bool>(out);
    }

    void PrintSummary() const {
        std::cout << "[" << auditor_name_ << "] checks=" << findings_.size()
                  << " pass=" << (findings_.size() - static_cast<std::size_t>(confirmed_findings_ + unverified_count_))
                  << " findings=" << confirmed_findings_
                  << " critical=" << confirmed_critical_
                  << " unverified=" << unverified_count_ << "\n";
    }

private:
    std::string auditor_name_;
    std::vector<AuditFinding> findings_;
    int confirmed_findings_{0};
    int confirmed_critical_{0};
    int unverified_count_{0};
};

}  // namespace adamz_audit
