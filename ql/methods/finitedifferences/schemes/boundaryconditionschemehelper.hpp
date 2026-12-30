/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2012 Klaus Spanderen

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


/*! \file boundaryconditionschemehelper.hpp
*/

#ifndef quantlib_boundary_condition_scheme_helper_hpp
#define quantlib_boundary_condition_scheme_helper_hpp

#include <ql/methods/finitedifferences/operators/fdmlinearopcomposite.hpp>
#include <ql/methods/finitedifferences/utilities/fdmboundaryconditionset.hpp>
#include <ql/qldefines.hpp>
#include <utility>
#include <vector>

namespace QuantLib {

    class BoundaryConditionSchemeHelper {
      public:
        typedef OperatorTraits<FdmLinearOp>::array_type array_type;
        typedef OperatorTraits<FdmLinearOp>::operator_type operator_type;

        explicit BoundaryConditionSchemeHelper(OperatorTraits<FdmLinearOp>::bc_set bcSet)
        : bcSet_(std::move(bcSet)) {}

        void applyBeforeApplying(operator_type& op) const {
            for (const auto& i : bcSet_)
                i->applyBeforeApplying(op);
        }
        void applyBeforeSolving(operator_type& op, array_type& a) const {
            for (const auto& i : bcSet_)
                i->applyBeforeSolving(op, a);
        }
        void applyAfterApplying(array_type& a) const {
            for (const auto& i : bcSet_)
                i->applyAfterApplying(a);
        }
        void applyAfterSolving(array_type& a) const {
            for (const auto& i : bcSet_)
                i->applyAfterSolving(a);
        }
        /*! Solves the implicit equation along the given direction with the
            Dirichlet values imposed inside the solve; overwriting them
            afterwards makes the step unstable on fine space grids.

            Operators don't expose their rows, so the plain solution is
            corrected with the responses to a unit source at each
            Dirichlet node, i.e., at each node that gets the same value
            from the smallest and the largest input.  The result is the
            same as solving with the rows of those nodes replaced by the
            boundary condition.

            Problems with several operator directions or more than two
            Dirichlet nodes are solved without correction.
        */
        array_type solveSplitting(const FdmLinearOpComposite& map,
                                  Size direction,
                                  const array_type& rhs,
                                  Real s) const {
            array_type y = map.solve_splitting(direction, rhs, s);
            if (bcSet_.empty() || map.size() > 1)
                return y;

            array_type fromMin(rhs.size(), QL_MIN_REAL), fromMax(rhs.size(), QL_MAX_REAL);
            applyAfterSolving(fromMin);
            applyAfterSolving(fromMax);
            std::vector<Size> dirichletNodes;
            for (Size i = 0; i < rhs.size(); ++i) {
                if (fromMin[i] == fromMax[i])
                    dirichletNodes.push_back(i);
            }
            if (dirichletNodes.size() > 2)
                return y;

            std::vector<array_type> responses;
            for (Size node : dirichletNodes) {
                array_type unitSource(rhs.size(), 0.0);
                unitSource[node] = 1.0;
                array_type response = map.solve_splitting(direction, unitSource, s);
                for (Size k = 0; k < responses.size(); ++k)
                    response -= response[dirichletNodes[k]] * responses[k];
                response /= response[node];
                y += Real(fromMin[node] - y[node]) * response;
                responses.push_back(std::move(response));
            }
            return y;
        }
        void setTime(Time t) const {
            for (const auto& i : bcSet_)
                i->setTime(t);
        }

      private:
        BoundaryConditionSchemeHelper() = default;
        OperatorTraits<FdmLinearOp>::bc_set bcSet_;
    };

}

#endif
