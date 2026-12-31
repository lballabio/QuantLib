/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2001, 2002, 2003 Sadruddin Rejeb
 Copyright (C) 2013 Peter Caspers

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

#include <ql/math/solvers1d/brent.hpp>
#include <ql/pricingengines/swap/discretizedswap.hpp>
#include <ql/pricingengines/swaption/jamshidianswaptionengine.hpp>
#include <cmath>
#include <map>

namespace QuantLib {

    class JamshidianSwaptionEngine::rStarFinder {
      public:
        rStarFinder(const ext::shared_ptr<OneFactorAffineModel>& model,
                    Real strike,
                    Time maturity,
                    Time valueTime,
                    const std::vector<Time>& payTimes,
                    const std::vector<Real>& amounts)
        : strike_(strike), discountRatios_(payTimes.size()),
          rateCoefficients_(payTimes.size()), amounts_(amounts) {

            /* Optimization: Since for exercise time t_e

               P(t_e,T;r) = A(t_e,T) exp(-B(t_e,T) r)

               the bond-price ratios used here in operator() are

               R_i(r) = P(t_e,T_i;r) / P(t_e,T_0;r)
                      = (A(t_e,T_i) / A(t_e,T_0)) exp(-[B(t_e,T_i)-B(t_e,T_0)] r)

               that is, they have the form

               R_i(r) = c_i exp(d_i r)

               where the c_i (discount ratios) and the d_i (rate coefficients) don't depend on r.

               The loop below determines c_i and d_i for each i by plugging r=0 and r=1
               in the formula, yielding

               R_i(0) = c_i
               R_i(1) = c_i exp(d_i)

               from which we get c_i = R_i(0) and d_i = log(R_i(1) / R_i(0)) that can be stored
               and used in discountBondRatio() to save computation time.
            */

            const Real valueDiscount0 = model->discountBond(maturity, valueTime, 0.0);
            const Real valueDiscount1 = model->discountBond(maturity, valueTime, 1.0);

            for (Size i = 0; i < payTimes.size(); ++i) {
                const Real discount0 = model->discountBond(maturity, payTimes[i], 0.0);
                const Real discount1 = model->discountBond(maturity, payTimes[i], 1.0);
                discountRatios_[i] = discount0 / valueDiscount0;
                rateCoefficients_[i] =
                    std::log((discount1 / valueDiscount1) / discountRatios_[i]);
            }
        }

        Real discountBondRatio(Size i, Rate x) const {
            return discountRatios_[i] * std::exp(rateCoefficients_[i] * x);
        }

        Real operator()(Rate x) const {
            Real value = strike_;
            for (Size i = 0; i < discountRatios_.size(); ++i)
                value -= amounts_[i] * discountBondRatio(i, x);
            return value;
        }
      private:
        Real strike_;
        std::vector<Real> discountRatios_, rateCoefficients_;
        const std::vector<Real>& amounts_;
    };

    void JamshidianSwaptionEngine::calculate() const {

        QL_REQUIRE(arguments_.settlementMethod != Settlement::ParYieldCurve,
                   "cash settled (ParYieldCurve) swaptions not priced with "
                   "JamshidianSwaptionEngine");

        QL_REQUIRE(arguments_.exercise->type() == Exercise::European,
                   "cannot use the Jamshidian decomposition "
                   "on exotic swaptions");

        QL_REQUIRE(arguments_.swap->spread() == 0.0, "non zero spread (" << arguments_.swap->spread() << ") not allowed");

        QL_REQUIRE(arguments_.nominal != Null<Real>(),
                   "non-constant nominals are not supported yet");

        QL_REQUIRE(!model_.empty(), "no model specified");

        Date referenceDate;
        DayCounter dayCounter;

        ext::shared_ptr<TermStructureConsistentModel> tsmodel =
            ext::dynamic_pointer_cast<TermStructureConsistentModel>(*model_);
        if (tsmodel != nullptr) {
            referenceDate = tsmodel->termStructure()->referenceDate();
            dayCounter = tsmodel->termStructure()->dayCounter();
        } else {
            referenceDate = termStructure_->referenceDate();
            dayCounter = termStructure_->dayCounter();
        }

        // models that don't fit a term structure provide their own
        // forwards, so there's no basis to add in that case
        const Handle<YieldTermStructure> discountCurve =
            tsmodel != nullptr ? tsmodel->termStructure() : Handle<YieldTermStructure>();

        // Receiving the fixed leg and paying the floating leg is the
        // same as buying a coupon bond for the nominal, except that
        // each floating coupon is worth basis*P(t,S) - P(t,T) instead
        // of P(t,S) - P(t,T).  The difference is an additional amount
        // at time S.  Here, S is the payment date of the previous
        // coupon, so that the nominals cancel out; the basis is
        // calculated consistently.
        Swaption::arguments basisArgs = arguments_;
        for (Size i=1; i<basisArgs.floatingResetDates.size(); i++)
            basisArgs.floatingResetDates[i] = basisArgs.floatingPayDates[i-1];
        const std::vector<Real> basis = detail::floatingLegBasis(basisArgs, discountCurve);

        std::map<Date, Real> cashFlows;
        for (Size i=0; i<arguments_.fixedPayDates.size(); i++)
            cashFlows[arguments_.fixedPayDates[i]] += arguments_.fixedCoupons[i];
        for (Size i=1; i<basis.size(); i++)
            cashFlows[arguments_.floatingPayDates[i-1]] -= arguments_.nominal*(basis[i]-1.0);
        cashFlows[arguments_.floatingPayDates.back()] += arguments_.nominal;
        const Real startAmount = arguments_.nominal*basis.front();

        Real maturity = dayCounter.yearFraction(referenceDate,
                                                arguments_.exercise->date(0));
        Time valueTime = dayCounter.yearFraction(referenceDate,
                                                 arguments_.floatingResetDates[0]);

        std::vector<Real> amounts;
        std::vector<Time> payTimes;
        for (const auto& [date, amount] : cashFlows) {
            amounts.push_back(amount);
            payTimes.push_back(dayCounter.yearFraction(referenceDate, date));
        }

        rStarFinder finder(*model_, startAmount, maturity, valueTime,
                           payTimes, amounts);
        Brent s1d;
        Rate minStrike = -10.0;
        Rate maxStrike = 10.0;
        s1d.setMaxEvaluations(10000);
        s1d.setLowerBound(minStrike);
        s1d.setUpperBound(maxStrike);
        Rate rStar = s1d.solve(finder, 1e-8, 0.05, minStrike, maxStrike);

        Option::Type w = arguments_.type==Swap::Payer ? Option::Put : Option::Call;

        Real value = 0.0;
        for (Size i=0; i<amounts.size(); i++) {
            Real strike = finder.discountBondRatio(i, rStar);
            // Looks like the swaption decomposed into individual options adjusted for maturity. Each individual option is valued by Hull-White (or other one-factor model).
            Real dboValue = model_->discountBondOption(
                                               w, strike, maturity, valueTime,
                                               payTimes[i]);
            value += amounts[i]*dboValue;
        }
        results_.value = value;
    }

}
