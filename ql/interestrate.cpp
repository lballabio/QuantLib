/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2004 Ferdinando Ametrano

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

#include <ql/interestrate.hpp>
#include <ql/utilities/dataformatters.hpp>
#include <iomanip>
#include <sstream>
#include <utility>

namespace QuantLib {

    // constructors

    InterestRate::InterestRate()
    : r_(Null<Real>()), comp_(Simple), freqMakesSense_(false), freq_(Real(NoFrequency)) {}

    InterestRate::InterestRate(Rate r, DayCounter dc, Compounding comp, Frequency freq)
    : r_(r), dc_(std::move(dc)), comp_(comp), freqMakesSense_(false) {

        if (comp_==Compounded || comp_==SimpleThenCompounded || comp_==CompoundedThenSimple) {
            freqMakesSense_ = true;
            QL_REQUIRE(freq!=Once && freq!=NoFrequency,
                       "frequency not allowed for this interest rate");
            freq_ = Real(freq);
        }
    }

    Real InterestRate::compoundFactor(Time t) const {

        QL_REQUIRE(t>=0.0, "negative time (" << t << ") not allowed");
        QL_REQUIRE(r_ != Null<Rate>(), "null interest rate");
        switch (comp_) {
          case Simple:
            return 1.0 + r_*t;
          case Compounded:
            return std::pow(1.0+r_/freq_, freq_*t);
          case Continuous:
            return std::exp(r_*t);
          case SimpleThenCompounded:
          case CompoundedThenSimple:
            QL_FAIL(comp_ << " is not supported for direct calculations: use the CashFlow methods");
          default:
            QL_FAIL("unknown compounding convention");
        }
    }

    Real InterestRate::discountFactorFirstDerivative(Time t) const {
        Real discount = discountFactor(t);
        switch (comp_) {
          case Simple:
            return -t * discount * discount;
          case Compounded: {
              Real freq = Real(frequency());
              Real compound = 1 + r_ / freq;
              return -t * discount / compound;
          }
          case Continuous:
            return -t * discount;
          case SimpleThenCompounded:
          case CompoundedThenSimple:
            QL_FAIL(comp_ << " is not supported for direct calculations: use the CashFlow methods");
          default:
            QL_FAIL("unknown compounding convention");
        }
    }

    Real InterestRate::discountFactorSecondDerivative(Time t) const {
        Real discount = discountFactor(t);
        switch (comp_) {
          case Simple:
            return 2.0 * t * t * discount * discount * discount;
          case Compounded: {
              Real freq = Real(frequency());
              Real compound = 1 + r_ / freq;
              return discount * t * (freq * t + 1.0) / (freq * compound * compound);
          }
          case Continuous:
            return t * t * discount;
          case SimpleThenCompounded:
          case CompoundedThenSimple:
            QL_FAIL(comp_ << " is not supported for direct calculations: use the CashFlow methods");
          default:
            QL_FAIL("unknown compounding convention");
        }
    }

    InterestRate InterestRate::impliedRate(Real compound,
                                           const DayCounter& resultDC,
                                           Compounding comp,
                                           Frequency freq,
                                           Time t) {
        return InterestRate(impliedRateValue(compound, comp, freq, t),
                            resultDC, comp, freq);
    }

    Rate InterestRate::impliedRateValue(Real compound,
                                        Compounding comp,
                                        Frequency freq,
                                        Time t) {

        QL_REQUIRE(compound>0.0, "positive compound factor required");
        if (comp == SimpleThenCompounded || comp == CompoundedThenSimple)
            QL_FAIL(comp << " is not supported for direct calculations: use the CashFlow methods");

        Rate r = Null<Rate>();
        // only at t == 0: for t > 0 the formulas below give 0 as well, and keep the
        // dependence on the inputs that automatic differentiation needs
        if (compound==1.0 && t==0.0) {
            r = 0.0;
        } else {
            QL_REQUIRE(t>0.0, "positive time (" << t << ") required");
            switch (comp) {
              case Simple:
                r = (compound - 1.0)/t;
                break;
              case Compounded:
                r = (std::pow(compound, 1.0/(Real(freq)*t))-1.0)*Real(freq);
                break;
              case Continuous:
                r = std::log(compound)/t;
                break;
              case SimpleThenCompounded:
              case CompoundedThenSimple:
                QL_FAIL(comp << " is not supported for direct calculations: use the CashFlow methods");
            }
        }
        // the InterestRate constructor's check, so the value form fails
        // exactly where impliedRate does
        if (comp==Compounded || comp==SimpleThenCompounded || comp==CompoundedThenSimple)
            QL_REQUIRE(freq!=Once && freq!=NoFrequency,
                       "frequency not allowed for this interest rate");
        return r;
    }


    std::ostream& operator<<(std::ostream& out, const InterestRate& ir) {
        if (ir.rate() == Null<Rate>())
            return out << "null interest rate";

        out << io::rate(ir.rate()) << " " << ir.dayCounter().name() << " ";
        switch (ir.compounding()) {
          case Simple:
            out << "simple compounding";
            break;
          case Compounded:
            switch (ir.frequency()) {
              case NoFrequency:
              case Once:
                QL_FAIL(ir.frequency() << " frequency not allowed "
                        "for this interest rate");
              default:
                out << ir.frequency() <<" compounding";
            }
            break;
          case Continuous:
            out << "continuous compounding";
            break;
          case SimpleThenCompounded:
            switch (ir.frequency()) {
              case NoFrequency:
              case Once:
                QL_FAIL(ir.frequency() << " frequency not allowed "
                        "for this interest rate");
              default:
                out << "simple compounding up to "
                    << Integer(12/ir.frequency()) << " months, then "
                    << ir.frequency() << " compounding";
            }
            break;
          case CompoundedThenSimple:
            switch (ir.frequency()) {
              case NoFrequency:
              case Once:
                QL_FAIL(ir.frequency() << " frequency not allowed "
                        "for this interest rate");
              default:
                out << "compounding up to "
                    << Integer(12/ir.frequency()) << " months, then "
                    << ir.frequency() << " simple compounding";
            }
            break;
          default:
            QL_FAIL("unknown compounding convention ("
                    << Integer(ir.compounding()) << ")");
        }
        return out;
    }

}
