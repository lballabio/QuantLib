/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2005, 2006 Theo Boafo
 Copyright (C) 2006, 2007 StatPro Italia srl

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

/*! \file binomialconvertibleengine.hpp
    \brief binomial engine for convertible bonds
*/

#ifndef quantlib_binomial_convertible_engine_hpp
#define quantlib_binomial_convertible_engine_hpp

#include <ql/instruments/bonds/convertiblebonds.hpp>
#include <ql/pricingengines/bond/discretizedconvertible.hpp>
#include <ql/methods/lattices/tflattice.hpp>
#include <ql/instruments/payoffs.hpp>
#include <ql/processes/blackscholesprocess.hpp>
#include <ql/termstructures/volatility/equityfx/blackconstantvol.hpp>
#include <ql/termstructures/yield/flatforward.hpp>
#include <utility>

namespace QuantLib {

    //! Binomial Tsiveriotis-Fernandes engine for convertible bonds
    /*! By default, the credit spread only applies to the part of the bond value
        due to coupons, redemption and puts; see TsiveriotisFernandesLattice.
        By default, the Tsiveriotis-Fernandes rule excludes cash received
        on an issuer call from the debt component.  Set
        \p includeCallPriceInDebt to true to discount that cash at the
        risky rate instead.  Conversion into shares is unaffected.

        \ingroup bondengines

        \test the correctness of the returned value is tested by
              checking it against published results, against closed
              formulas and in a few corner cases.
    */
    template <class T>
    class BinomialConvertibleEngine : public ConvertibleBond::engine {
      public:
        BinomialConvertibleEngine(ext::shared_ptr<GeneralizedBlackScholesProcess> process,
                                  Size timeSteps,
                                  const Handle<Quote>& creditSpread,
                                  DividendSchedule dividends = DividendSchedule())
        : BinomialConvertibleEngine(std::move(process), timeSteps, creditSpread,
                                    std::move(dividends), false) {}

        BinomialConvertibleEngine(ext::shared_ptr<GeneralizedBlackScholesProcess> process,
                                  Size timeSteps,
                                  const Handle<Quote>& creditSpread,
                                  DividendSchedule dividends,
                                  bool includeCallPriceInDebt)
        : process_(std::move(process)), timeSteps_(timeSteps),
          dividends_(std::move(dividends)), creditSpread_(creditSpread),
          includeCallPriceInDebt_(includeCallPriceInDebt)
           {
            QL_REQUIRE(timeSteps>0,
                       "timeSteps must be positive, " << timeSteps <<
                       " not allowed");

            registerWith(process_);
            registerWith(creditSpread);
        }
        void calculate() const override;
        const Handle<Quote>& creditSpread() const { return creditSpread_; }
        const DividendSchedule& dividends() const { return dividends_; }

      private:
        ext::shared_ptr<GeneralizedBlackScholesProcess> process_;
        Size timeSteps_;
        DividendSchedule dividends_;
        Handle<Quote> creditSpread_;
        bool includeCallPriceInDebt_;
    };


    template <class T>
    void BinomialConvertibleEngine<T>::calculate() const {

        DayCounter rfdc  = process_->riskFreeRate()->dayCounter();
        DayCounter divdc = process_->dividendYield()->dayCounter();
        DayCounter voldc = process_->blackVolatility()->dayCounter();
        Calendar volcal = process_->blackVolatility()->calendar();

        Real s0 = process_->x0();
        QL_REQUIRE(s0 > 0.0, "negative or null underlying");
        Volatility v = process_->blackVolatility()->blackVol(
            arguments_.exercise->lastDate(), s0);
        Date maturityDate = arguments_.exercise->lastDate();
        Rate riskFreeRate = process_->riskFreeRate()->zeroRate(
            maturityDate, rfdc, Continuous, NoFrequency);
        Rate q = process_->dividendYield()->zeroRate(
            maturityDate, divdc, Continuous, NoFrequency);
        Date referenceDate = process_->riskFreeRate()->referenceDate();

        // Subtract every dividend that has not yet occurred as of the
        // evaluation date. Note that a dividend falling strictly between the
        // evaluation date and the settlement date is subtracted here but never
        // added back: the tree prices the bond at the settlement date, where
        // the underlying already reflects that dividend as already paid, so
        // dropping it on the spot is the correct thing to do.
        Size i;
        for (i=0; i<dividends_.size(); i++) {
            if (dividends_[i]->date() >= referenceDate)
                s0 -= dividends_[i]->amount() *
                      process_->riskFreeRate()->discount(dividends_[i]->date());
        }
        QL_REQUIRE(s0 > 0.0,
            "negative value after subtracting dividends");

        // Roll the spot forward from the evaluation date to the settlement
        // date by dividing out the discount factor between the two. This is
        // correct even in the absence of any dividends: the tree and
        // DiscretizedConvertible anchor all dividend/coupon/callability times
        // at arguments_.settlementDate (see issue #2701), so the spot the
        // tree prices from must be the settlement-date forward price, not the
        // evaluation-date spot.
        s0 /= process_->riskFreeRate()->discount(arguments_.settlementDate);

        // binomial trees with constant coefficient
        Handle<Quote> underlying(ext::make_shared<SimpleQuote>(s0));
        Handle<YieldTermStructure> flatRiskFree(ext::make_shared<FlatForward>(referenceDate, riskFreeRate, rfdc));
        Handle<YieldTermStructure> flatDividends(
            ext::make_shared<FlatForward>(referenceDate, q, divdc));
        Handle<BlackVolTermStructure> flatVol(ext::make_shared<BlackConstantVol>(referenceDate, volcal, v, voldc));

        Time maturity = rfdc.yearFraction(arguments_.settlementDate, maturityDate);
        Real strike = arguments_.redemption / arguments_.conversionRatio ;

        auto bs = ext::make_shared<GeneralizedBlackScholesProcess>(underlying, flatDividends, flatRiskFree, flatVol);
        auto tree = ext::make_shared<T>(bs, maturity, timeSteps_, strike);

        Real creditSpread = creditSpread_->value();

        auto lattice = ext::make_shared<TsiveriotisFernandesLattice<T>>(
            tree, riskFreeRate, maturity, timeSteps_, creditSpread, v, q);

        DiscretizedConvertible convertible(arguments_, bs, dividends_, creditSpread_,
                                           TimeGrid(maturity, timeSteps_), includeCallPriceInDebt_);

        convertible.initialize(lattice, maturity);
        convertible.rollback(0.0);
        results_.value = results_.settlementValue = convertible.presentValue();
        QL_ENSURE(results_.value < std::numeric_limits<Real>::max(),
                  "floating-point overflow on tree grid");
    }

}


#endif
