/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2026 Raghav Subbarao

 This file is part of QuantLib, a free-software/open-source library
 for financial quantitative analysts and developers - http://quantlib.org/

 QuantLib is free software: you can redistribute it and/or modify it
 under the terms of the QuantLib license.  You should have received a
 copy of the license along with this program; if not, please email
 <quantlib-dev@lists.sf.net>. The license is also available online at
 <https://www.quantlib.org/license.shtml>.

 This program is distributed in the hope that it will be useful, but WITHOUT
 ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 FOR A PARTICULAR PURPOSE.  See the license for more details.
*/

#include <ql/experimental/fxslv/fxpnlexplain.hpp>
#include <algorithm>
#include <set>
#include <string>

namespace QuantLib {

    // the P&L explain along market changes

    Real FxPnlExplain::explained() const {
        Real sum = 0.0;
        for (Size i = 0; i < firstOrder.size(); ++i) {
            sum += firstOrder[i] + secondOrder[i];
            for (Size j = i + 1; j < firstOrder.size(); ++j)
                sum += cross[i][j];
        }
        return sum;
    }

    std::vector<std::pair<Size, Size>> fxSpotCrossTerms(const FxRiskEngine& engine) {
        const auto& changes = engine.changes();
        Size spot = Null<Size>();
        for (Size i = 0; i < changes.size(); ++i) {
            if (changes[i]->name().compare(0, 4, "spot") == 0) {
                QL_REQUIRE(spot == Null<Size>(), "two spot changes: "
                                                     << changes[spot]->name() << ", "
                                                     << changes[i]->name());
                spot = i;
            }
        }
        std::vector<std::pair<Size, Size>> result;
        if (spot == Null<Size>())
            return result;
        for (Size i = 0; i < changes.size(); ++i)
            if (i != spot && changes[i]->isDifferentiable())
                result.emplace_back(std::min(spot, i), std::max(spot, i));
        return result;
    }

    FxPnlExplain fxPnlExplain(const FxRiskEngine& engine,
                              const FxPositionPricer& pricer,
                              const FxPairMarket& next) {
        return fxPnlExplain(engine, pricer, next, fxSpotCrossTerms(engine));
    }

    FxPnlExplain fxPnlExplain(const FxRiskEngine& engine,
                              const FxPositionPricer& pricer,
                              const FxPairMarket& next,
                              const std::vector<std::pair<Size, Size>>& crossTerms) {
        const auto& changes = engine.changes();
        const Size n = changes.size();
        const FxPairMarket& today = engine.market();
        QL_REQUIRE(next.asOf() >= today.asOf(), "the next market (" << next.asOf()
                                                    << ") is before today's (" << today.asOf()
                                                    << ")");

        // ------------------------------------------------------------------
        // TO REVIEW (vanna vs navva): with change i applied before change j
        // on the walk, the cross term of the expansion is second[j][i], the
        // derivative along the LATER change taken on markets moved by the
        // EARLIER one.  For spot then the ATM vol that is navva, the change
        // of vega with spot, and not vanna, the change of delta with vol,
        // which the vanilla report shows (fxVanillaGreeks()).  The two are
        // equal when the changes commute (sticky delta: quotes held as spot
        // moves); with dynamics that move the quotes (sticky strike,
        // Bartlett) they differ by vega times the change of the dynamics'
        // vol move with the vol level, and near the forward even in sign.
        // Navva hardly depends on the dynamics: the dynamics enter through
        // the delta and gamma of the spot change instead, so the vol lines
        // are the vol move the dynamics did not expect.  So the spot x vol
        // line of this explain will not reconcile with the report's vanna;
        // the report should show navva beside it.  The other order (vol
        // before spot) would use vanna, but would measure the vol change
        // before the dynamics moved the quotes.
        //
        // TO REVIEW (parallel vol changes): a dynamics that moves the quotes
        // (Bartlett, sticky strike) moves each pillar and delta by its own
        // amount, so the rest of the quotes' move after the spot change is
        // not parallel.  The parallel ATM, RR and BF changes of
        // fxStandardChanges() then leave part of it, 5-10% of the P&L on
        // the test market, to the unspanned residual; fxBucketedChanges()
        // spans it (residual 1e-6 of the P&L).  So an explain wants the
        // bucketed changes, summed by kind for display, while a risk
        // report can keep the parallel ones.
        // ------------------------------------------------------------------
        std::set<std::pair<Size, Size>> pairs;
        for (const auto& p : crossTerms) {
            QL_REQUIRE(p.first != p.second, "cross term (" << p.first << ", " << p.first
                                                           << ") is a diagonal one");
            const Size i = std::min(p.first, p.second), j = std::max(p.first, p.second);
            pairs.emplace(j, i); // along the later change, on markets moved by the earlier
        }
        const FxSensitivities sensitivities = engine.sensitivities(
            pricer, std::vector<std::pair<Size, Size>>(pairs.begin(), pairs.end()));

        FxPnlExplain result;
        result.names = sensitivities.names;
        result.startValue = sensitivities.value;
        result.sizes = Array(n, 0.0);
        result.firstOrder = Array(n, 0.0);
        result.secondOrder = Array(n, 0.0);
        result.cross = Matrix(n, n, 0.0);

        // the walk: each change measured from the market with the earlier
        // ones applied, and applied to it, on that market's date
        FxPairMarket m = today;
        Real value = result.startValue; // the value of m, while known
        for (Size k = 0; k < n; ++k) {
            const FxMarketChange& change = *changes[k];
            Real size;
            {
                FxEvaluationDateScope scope(m.asOf());
                size = change.measured(m, next);
            }
            result.sizes[k] = size;
            if (change.isDifferentiable()) {
                FxEvaluationDateScope scope(m.asOf());
                result.firstOrder[k] = sensitivities.first[k] * size;
                result.secondOrder[k] = 0.5 * sensitivities.second[k][k] * size * size;
                m = change.applied(m, size);
                value = Null<Real>();
            } else {
                // finite: its P&L on the walk, the changed market built
                // and priced on the date it moves to
                if (value == Null<Real>())
                    value = fxValueOn(pricer, m);
                const Date date = change.applied(m, size).asOf();
                FxEvaluationDateScope scope(date);
                m = change.applied(m, size);
                const Real after = pricer.value(m);
                result.firstOrder[k] = after - value;
                value = after;
            }
        }
        for (const auto& p : pairs) {
            const Size j = p.first, i = p.second;
            result.cross[i][j] = sensitivities.second[j][i] * result.sizes[i] * result.sizes[j];
        }
        result.pathEndValue = value != Null<Real>() ? value : fxValueOn(pricer, m);
        result.endValue = fxValueOn(pricer, next);
        return result;
    }

    namespace {

        bool endsWith(const std::string& s, const std::string& suffix) {
            return s.size() > suffix.size() &&
                   s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
        }

        // the kind of a change of one quote (fxBucketedChanges()), or its own name
        std::string quoteKind(const std::string& name) {
            if (name.find(' ') == std::string::npos || name == "parallel ATM")
                return name;
            if (endsWith(name, " ATM"))
                return "ATM";
            if (endsWith(name, "RR"))
                return "risk reversals";
            if (endsWith(name, "BF"))
                return "butterflies";
            return name;
        }

    }

    FxPnlExplain fxPnlExplainByKind(const FxPnlExplain& explain) {
        const Size n = explain.names.size();
        // the line each change goes to
        std::vector<Size> line(n);
        std::vector<std::string> names;
        std::vector<Size> members;
        for (Size i = 0; i < n; ++i) {
            const std::string kind = quoteKind(explain.names[i]);
            const auto found = std::find(names.begin(), names.end(), kind);
            line[i] = static_cast<Size>(found - names.begin());
            if (found == names.end()) {
                names.push_back(kind);
                members.push_back(0);
            }
            ++members[line[i]];
        }
        const Size m = names.size();

        FxPnlExplain r;
        r.names = names;
        r.startValue = explain.startValue;
        r.pathEndValue = explain.pathEndValue;
        r.endValue = explain.endValue;
        r.sizes = Array(m, 0.0);
        r.firstOrder = Array(m, 0.0);
        r.secondOrder = Array(m, 0.0);
        r.cross = Matrix(m, m, 0.0);
        for (Size i = 0; i < n; ++i) {
            const Size a = line[i];
            r.sizes[a] = members[a] == 1 ? explain.sizes[i] : Null<Real>();
            r.firstOrder[a] += explain.firstOrder[i];
            r.secondOrder[a] += explain.secondOrder[i];
            for (Size j = i + 1; j < n; ++j) {
                const Size b = line[j];
                if (a == b)
                    r.secondOrder[a] += explain.cross[i][j];
                else
                    r.cross[std::min(a, b)][std::max(a, b)] += explain.cross[i][j];
            }
        }
        return r;
    }

}
