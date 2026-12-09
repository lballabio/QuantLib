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

#include <ql/exercise.hpp>
#include <ql/experimental/fxslv/fxfdvanillaengine.hpp>
#include <ql/methods/finitedifferences/meshers/fdmblackscholesmesher.hpp>
#include <ql/methods/finitedifferences/meshers/fdmmeshercomposite.hpp>
#include <ql/methods/finitedifferences/operators/fdmlinearoplayout.hpp>
#include <ql/methods/finitedifferences/solvers/fdmblackscholessolver.hpp>
#include <ql/methods/finitedifferences/stepconditions/fdmstepconditioncomposite.hpp>
#include <ql/methods/finitedifferences/utilities/fdminnervaluecalculator.hpp>
#include <ql/methods/finitedifferences/utilities/fdmtimedepdirichletboundary.hpp>
#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>

namespace QuantLib {

    namespace {

        // Dirichlet conditions at both edges of the log-spot grid, set to
        // the option's value there; the time the scheme passes is process
        // time from today
        FdmBoundaryConditionSet
        dirichletBoundaries(const ext::shared_ptr<FdmMesher>& mesher,
                            const ext::shared_ptr<GeneralizedBlackScholesProcess>& process,
                            const StrikedTypePayoff& payoff,
                            bool earlyExercise,
                            Time maturity) {
            using Side = FdmTimeDepDirichletBoundary::Side;
            const Array& x = mesher->locations(0);
            const Real sMin = std::exp(x[0]), sMax = std::exp(x[x.size() - 1]);
            const Real strike = payoff.strike();
            const auto foreign = process->dividendYield();
            const auto domestic = process->riskFreeRate();
            const Real phi = payoff.optionType() == Option::Call ? 1.0 : -1.0;
            auto inTheMoney = [=](Real s) {
                return std::function<Real(Real)>([=](Time t) {
                    const Real forward =
                        phi * (s * foreign->discount(maturity) / foreign->discount(t) -
                               strike * domestic->discount(maturity) / domestic->discount(t));
                    return earlyExercise ? std::max(forward, phi * (s - strike)) : forward;
                });
            };
            const auto zero = std::function<Real(Real)>([](Time) { return 0.0; });
            const bool call = phi > 0.0;
            return {ext::make_shared<FdmTimeDepDirichletBoundary>(
                        mesher, call ? zero : inTheMoney(sMin), 0, Side::Lower),
                    ext::make_shared<FdmTimeDepDirichletBoundary>(
                        mesher, call ? inTheMoney(sMax) : zero, 0, Side::Upper)};
        }

    }

    FxFdBlackScholesVanillaEngine::FxFdBlackScholesVanillaEngine(
        ext::shared_ptr<GeneralizedBlackScholesProcess> process,
        Size tGrid,
        Size xGrid,
        bool localVol)
    : process_(std::move(process)), tGrid_(tGrid), xGrid_(xGrid), localVol_(localVol) {
        QL_REQUIRE(process_, "no process given");
        QL_REQUIRE(tGrid_ > 0 && xGrid_ > 2, "the grid needs time steps and three spot points");
        registerWith(process_);
    }

    FxFdBlackScholesVanillaEngine::FxFdBlackScholesVanillaEngine(
        ext::shared_ptr<GeneralizedBlackScholesProcess> process,
        ext::shared_ptr<FdmMesher> mesher,
        Size tGrid,
        bool localVol)
    : process_(std::move(process)), mesher_(std::move(mesher)), tGrid_(tGrid), xGrid_(0),
      localVol_(localVol) {
        QL_REQUIRE(process_, "no process given");
        QL_REQUIRE(mesher_, "no mesher given");
        QL_REQUIRE(mesher_->layout()->dim().size() == 1, "a one-dimensional spot grid is required");
        QL_REQUIRE(tGrid_ > 0, "the grid needs time steps");
        registerWith(process_);
    }

    ext::shared_ptr<FdmMesher> FxFdBlackScholesVanillaEngine::makeMesher(
        const ext::shared_ptr<GeneralizedBlackScholesProcess>& process,
        Time maturity,
        Real strike,
        Size xGrid) {
        return ext::make_shared<FdmMesherComposite>(ext::make_shared<FdmBlackScholesMesher>(
            xGrid, process, maturity, strike, Null<Real>(), Null<Real>(), 0.0001, 1.5,
            std::pair<Real, Real>(strike, 0.1)));
    }

    void FxFdBlackScholesVanillaEngine::calculate() const {
        const auto payoff = ext::dynamic_pointer_cast<StrikedTypePayoff>(arguments_.payoff);
        QL_REQUIRE(payoff, "non-striked payoff given");
        const Time maturity = process_->time(arguments_.exercise->lastDate());
        const auto mesher =
            mesher_ ? mesher_ : makeMesher(process_, maturity, payoff->strike(), xGrid_);
        const auto calculator = ext::make_shared<FdmLogInnerValue>(payoff, mesher, 0);
        const auto conditions = FdmStepConditionComposite::vanillaComposite(
            DividendSchedule(), arguments_.exercise, mesher, calculator,
            process_->riskFreeRate()->referenceDate(), process_->riskFreeRate()->dayCounter());
        const bool earlyExercise = arguments_.exercise->type() != Exercise::European;
        const FdmSolverDesc solverDesc = {
            mesher,     dirichletBoundaries(mesher, process_, *payoff, earlyExercise, maturity),
            conditions, calculator,
            maturity,   tGrid_,
            0};
        const FdmBlackScholesSolver solver(Handle<GeneralizedBlackScholesProcess>(process_),
                                           payoff->strike(), solverDesc, FdmSchemeDesc::Douglas(),
                                           localVol_, -Null<Real>());
        const Real spot = process_->x0();
        results_.value = solver.valueAt(spot);
        results_.delta = solver.deltaAt(spot);
        results_.gamma = solver.gammaAt(spot);
    }

}
