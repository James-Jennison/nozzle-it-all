#include "PrintEvidence.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>
#include <vector>

namespace Slic3r { namespace PrintEvidence {

long long parse_duration(const std::string &text)
{
    long long total = 0;
    bool      any   = false;
    size_t    i     = 0;
    while (i < text.size()) {
        while (i < text.size() && std::isspace((unsigned char) text[i]))
            ++i;
        if (i >= text.size())
            break;
        if (!std::isdigit((unsigned char) text[i]))
            return -1;
        long long n = 0;
        while (i < text.size() && std::isdigit((unsigned char) text[i]))
            n = n * 10 + (text[i++] - '0');
        if (i >= text.size())
            return -1;
        switch (text[i++]) {
        case 'd': total += n * 86400; break;
        case 'h': total += n * 3600; break;
        case 'm': total += n * 60; break;
        case 's': total += n; break;
        default: return -1;
        }
        any = true;
    }
    return any ? total : -1;
}

std::string format_duration(long long s)
{
    if (s < 0)
        return {};
    if (s < 60)
        return std::to_string(s) + "s";
    const long long m = (s + 30) / 60;
    if (m < 60)
        return std::to_string(m) + "m";
    return std::to_string(m / 60) + "h " + std::to_string(m % 60) + "m";
}

std::vector<Row> rows(const std::vector<U1Jobs::Job> &jobs, const std::string &printer)
{
    std::vector<const U1Jobs::Job *> mine;
    for (const U1Jobs::Job &job : jobs)
        if (job.state == U1Jobs::State::Completed && U1Jobs::same_printer(job.printer, printer))
            mine.push_back(&job);
    std::sort(mine.begin(), mine.end(), [](const U1Jobs::Job *a, const U1Jobs::Job *b) { return a->created_ms > b->created_ms; });
    std::vector<Row> out;
    for (const U1Jobs::Job *job : mine) {
        Row r;
        r.id          = job->id;
        r.file        = job->origin.file_name;
        r.estimated_s = parse_duration(job->origin.estimated_time);
        if (job->started_ms > 0 && job->ended_ms > job->started_ms)
            r.actual_s = (job->ended_ms - job->started_ms) / 1000;
        for (const auto &f : job->origin.filaments)
            r.estimated_g += f.grams;
        if (job->fed_part >= 0. && r.estimated_g > 0.)
            r.fed_g = job->fed_part * r.estimated_g;
        r.machine = U1Jobs::state_name(job->state);
        r.person  = job->assessment;
        out.push_back(std::move(r));
    }
    return out;
}

Summary summarize(const std::vector<Row> &rows)
{
    auto middle = [](std::vector<double> v) {
        std::sort(v.begin(), v.end());
        return v.size() % 2 ? v[v.size() / 2] : 0.5 * (v[v.size() / 2 - 1] + v[v.size() / 2]);
    };
    std::vector<double> times, grams;
    for (const Row &r : rows) {
        if (r.estimated_s > 0 && r.actual_s > 0)
            times.push_back(double(r.actual_s) / double(r.estimated_s));
        if (r.estimated_g > 0. && r.fed_g >= 0.)
            grams.push_back(r.fed_g / r.estimated_g);
    }
    Summary s;
    s.prints  = int(times.size());
    s.weighed = int(grams.size());
    if (s.prints >= kEnough)
        s.time_ratio = middle(times);
    if (s.weighed >= kEnough)
        s.material_ratio = middle(grams);
    return s;
}

}} // namespace Slic3r::PrintEvidence
